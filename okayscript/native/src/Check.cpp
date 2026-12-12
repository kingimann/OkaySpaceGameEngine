// The module-file checker (Check.hpp). Written for this project from the design note's sections 2 (types, literal
// typing, widening) and 3 (read-only parameters, `unsafe`); definite assignment is the usual forward data-flow idea
// (a variable is set on every path that reaches a read), done while walking the statements. Our own code.
#include "Check.hpp"
#include "CompileTime.hpp"

#include "Diag.hpp"
#include "okayscript/TypeNames.hpp"   // the removed type names (shared with the script VM)

#include <algorithm>
#include <cctype>
#include <tuple>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <set>
#include <utility>

namespace okayscript {
namespace native {
// The checked place `e` is behind a raw pointer: `*p`, `p[i]`, or a field or array element of one (unsafe code; the
// checker does not track moves there and the lowering does not clean up what an assignment overwrites there).
bool BehindRawPointer(const Expr& e) {
    const Expr* r = &e;
    while (r->kind == ExprKind::Field ||
           (r->kind == ExprKind::Index && r->kids[0]->ty && r->kids[0]->ty->kind == Type::Kind::Array))
        r = r->kids[0].get();
    if (r->kind == ExprKind::Unary && r->op == "*") return true;
    return r->kind == ExprKind::Index && r->kids[0]->ty && r->kids[0]->ty->kind == Type::Kind::Ptr;
}

// Design note 3.1 rule 1: a value needs cleanup when its type has a Cleanup method, or holds a value that does
// (the types must be laid out). Worked out once per type and kept in Type::cleanup; the lowering asks it too.
// The name a method is shown by: the constructor and the destructor are the methods Init and Cleanup inside the
// compiler (names a program cannot write since 2026-12-05).
namespace {
std::vector<std::string>* visibilityList = nullptr;
}
void SetVisibilityList(std::vector<std::string>* out) { visibilityList = out; }
std::vector<std::string>* VisibilityListOut() { return visibilityList; }

int RootStruct(const Program& P, int sid) {
    const int t = P.structs[static_cast<std::size_t>(sid)].templ;
    return t >= 0 ? t : sid;
}
bool SameModule(const std::string& a, const std::string& b) {
    return a == b || (IsLibraryModule(a) && IsLibraryModule(b));
}
bool MemberSeen(const Program& P, int sid, Visibility vis, const std::string& declModule, const std::string& useModule,
                int useMethodOf) {
    if (vis == Visibility::Public) return true;
    if (!SameModule(useModule, declModule)) return false;
    if (vis == Visibility::Internal) return true;
    return useModule == declModule && useMethodOf >= 0 && RootStruct(P, useMethodOf) == RootStruct(P, sid);
}

std::string MemberWord(const std::string& name) {
    return name == "Init" ? "constructor" : name == "Cleanup" ? "destructor" : name;
}

std::vector<const Expr*> CallArgsWithReceiver(const Expr& call) {
    std::vector<const Expr*> args;
    if (call.kids.empty() || !call.kids[0]) return args;
    if (call.kids[0]->kind == ExprKind::Field && call.thisMode >= 0 && !call.kids[0]->kids.empty())
        args.push_back(call.kids[0]->kids[0].get());
    for (std::size_t i = 1; i < call.kids.size(); ++i) args.push_back(call.kids[i].get());
    return args;
}

bool TypeNeedsCleanup(const Program& P, const Type* t) {
    if (t->cleanup >= 0) return t->cleanup == 1;
    // a closure may own its captures, an interface value its struct, a type parameter anything (section 29); a class
    // reference and a weak one hold a count of their object (section 38)
    bool need = t->kind == Type::Kind::Func || t->kind == Type::Kind::Iface || t->kind == Type::Kind::Param ||
                t->kind == Type::Kind::Weak || t->isClass;
    if (t->isClass) {
    } else if (t->kind == Type::Kind::Array) {
        need = TypeNeedsCleanup(P, t->elem);
    } else if (t->kind == Type::Kind::Struct) {
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        need = si.methods.count("Cleanup") != 0;
        for (const FieldInfo& f : si.fields) need = TypeNeedsCleanup(P, f.type) || need;
    } else if (t->kind == Type::Kind::Enum) {
        for (const VariantInfo& v : P.enums[static_cast<std::size_t>(t->enumId)].variants)
            for (const FieldInfo& f : v.fields) need = TypeNeedsCleanup(P, f.type) || need;
    }
    t->cleanup = need ? 1 : 0;
    return need;
}

// Design note 22.1, "Values that hold a lock": a value of okay.sync (an Atomic, a Mutex, a Channel ..), or a struct,
// array or enum case that holds one by value. Its bytes are shared state other threads use, so it is never copied: a
// plain parameter lends the caller's own value (by its address), and `=`, `own` and the like move it.
bool TypeHoldsLock(const Program& P, const Type* t) {
    if (t->isClass) return false;  // a reference: the object is not copied
    if (t->kind == Type::Kind::Array) return TypeHoldsLock(P, t->elem);
    if (t->kind == Type::Kind::Struct) {
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        const StructInfo& tp = si.templ >= 0 ? P.structs[static_cast<std::size_t>(si.templ)] : si;
        if (tp.module == "okay.sync") return true;
        for (const FieldInfo& f : si.fields)
            if (TypeHoldsLock(P, f.type)) return true;
        return false;
    }
    if (t->kind == Type::Kind::Enum)
        for (const VariantInfo& v : P.enums[static_cast<std::size_t>(t->enumId)].variants)
            for (const FieldInfo& f : v.fields)
                if (TypeHoldsLock(P, f.type)) return true;
    return false;
}

bool TypeHasInits(const Program& P, const Type* t) {
    if (t->inits >= 0) return t->inits == 1;
    bool has = false;
    if (t->isClass) {  // a reference: the object's starting values are set when it is made (section 38)
    } else if (t->kind == Type::Kind::Array) {
        has = TypeHasInits(P, t->elem);
    } else if (t->kind == Type::Kind::Struct) {
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        has = si.methods.count("$init") != 0;
        for (const FieldInfo& f : si.fields) has = TypeHasInits(P, f.type) || has;
    }
    t->inits = has ? 1 : 0;
    return has;
}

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

// ---- copies of declarations, for the instances of generics (each instance is checked and annotated on its own copy)
std::unique_ptr<TypeRef> CloneType(const TypeRef* t);
std::unique_ptr<Expr> CloneExpr(const Expr* e);
std::unique_ptr<Stmt> CloneStmt(const Stmt* s);
FuncDecl CloneFunc(const FuncDecl& f);

std::vector<std::unique_ptr<TypeRef>> CloneTypes(const std::vector<std::unique_ptr<TypeRef>>& v) {
    std::vector<std::unique_ptr<TypeRef>> out;
    for (const auto& t : v) out.push_back(CloneType(t.get()));
    return out;
}
std::unique_ptr<TypeRef> CloneType(const TypeRef* t) {
    if (!t) return nullptr;
    auto c = std::make_unique<TypeRef>();
    c->kind = t->kind;
    c->name = t->name;
    c->elem = CloneType(t->elem.get());
    c->size = CloneExpr(t->size.get());
    c->args = CloneTypes(t->args);
    c->cFunc = t->cFunc;
    c->readOnly = t->readOnly;
    c->error = CloneType(t->error.get());
    c->line = t->line;
    c->col = t->col;
    return c;
}
Pattern ClonePattern(const Pattern& p);
std::unique_ptr<Stmt> CloneStmt(const Stmt* s);
std::unique_ptr<Expr> CloneExpr(const Expr* e) {
    if (!e) return nullptr;
    auto c = std::make_unique<Expr>();
    c->kind = e->kind;
    c->line = e->line;
    c->col = e->col;
    c->text = e->text;
    c->op = e->op;
    c->boolValue = e->boolValue;
    if (e->kind == ExprKind::Char) c->value = e->value;  // the parser's code point
    for (const auto& k : e->kids) c->kids.push_back(CloneExpr(k.get()));
    c->fieldNames = e->fieldNames;
    c->fieldLines = e->fieldLines;
    c->fieldCols = e->fieldCols;
    c->type = CloneType(e->type.get());
    c->parens = e->parens;
    c->refArg = e->refArg;
    c->ownArg = e->ownArg;
    c->spawn = e->spawn;
    c->tryKind = e->tryKind;
    c->orElse = CloneExpr(e->orElse.get());
    c->typeArgs = CloneTypes(e->typeArgs);
    c->argNames = e->argNames;  // design note 75
    c->argNameLines = e->argNameLines;
    c->argNameCols = e->argNameCols;
    c->qual = e->qual;
    if (e->lambda) c->lambda = std::make_shared<FuncDecl>(CloneFunc(*e->lambda));
    c->owning = e->owning;
    if (e->stmt) c->stmt = std::shared_ptr<Stmt>(CloneStmt(e->stmt.get()));
    if (e->pattern) c->pattern = std::make_shared<Pattern>(ClonePattern(*e->pattern));
    c->attr = e->attr;  // read only after the parser
    c->metaField = e->metaField;
    c->caseField = e->caseField;
    c->caseMake = e->caseMake;
    c->marks = e->marks;
    if (e->caseField >= 0 || e->caseMake >= 0) {
        c->made = e->made;
        c->fieldOffset = e->fieldOffset;
    }
    return c;
}
Pattern ClonePattern(const Pattern& p) {
    Pattern c;
    c.kind = p.kind;
    c.name = p.name;
    c.literal = CloneExpr(p.literal.get());
    c.high = CloneExpr(p.high.get());
    c.inclusive = p.inclusive;
    for (const Pattern& s : p.subs) c.subs.push_back(ClonePattern(s));
    c.hasParens = p.hasParens;
    c.line = p.line;
    c.col = p.col;
    return c;
}
std::unique_ptr<Stmt> CloneStmt(const Stmt* s) {
    if (!s) return nullptr;
    auto c = std::make_unique<Stmt>();
    c->kind = s->kind;
    c->line = s->line;
    c->col = s->col;
    for (const auto& b : s->body) c->body.push_back(CloneStmt(b.get()));
    c->name = s->name;
    c->nameLine = s->nameLine;
    c->nameCol = s->nameCol;
    c->declType = CloneType(s->declType.get());
    c->expr = CloneExpr(s->expr.get());
    c->target = CloneExpr(s->target.get());
    c->op = s->op;
    c->thenS = CloneStmt(s->thenS.get());
    c->elseS = CloneStmt(s->elseS.get());
    c->loop = CloneStmt(s->loop.get());
    c->init = CloneStmt(s->init.get());
    c->step = CloneStmt(s->step.get());
    c->opLine = s->opLine;
    c->opCol = s->opCol;
    c->idxName = s->idxName;
    c->idxLine = s->idxLine;
    c->idxCol = s->idxCol;
    for (const auto& cv : s->caseValues) {
        std::vector<std::unique_ptr<Expr>> vs;
        for (const auto& v : cv) vs.push_back(CloneExpr(v.get()));
        c->caseValues.push_back(std::move(vs));
    }
    c->caseLines = s->caseLines;
    c->caseCols = s->caseCols;
    for (const MatchArm& a : s->arms) {
        MatchArm m;
        m.pattern = ClonePattern(a.pattern);
        m.guard = CloneExpr(a.guard.get());
        m.body = CloneStmt(a.body.get());
        m.line = a.line;
        m.col = a.col;
        c->arms.push_back(std::move(m));
    }
    c->choice = CloneExpr(s->choice.get());
    c->walkType = s->walkType;
    c->walkCase = s->walkCase;
    c->walkGuards = s->walkGuards;
    c->names = s->names;  // round E6
    c->rangeVar = s->rangeVar;
    c->byRef = s->byRef;
    c->label = s->label;  // design note 116.2
    c->labelLine = s->labelLine;
    c->labelCol = s->labelCol;
    return c;
}
FuncDecl CloneFunc(const FuncDecl& f) {
    FuncDecl c;
    c.name = f.name;
    c.line = f.line;
    c.col = f.col;
    c.isPublic = f.isPublic;
    c.vis = f.vis;  // design note 75
    c.visWritten = f.visWritten;
    c.declLine = f.declLine;
    c.declCol = f.declCol;
    c.propertyOf = f.propertyOf;
    c.isUnsafe = f.isUnsafe;
    c.result = CloneType(f.result.get());
    c.errorType = CloneType(f.errorType.get());
    c.refResult = f.refResult;
    c.cExport = f.cExport;
    c.cExtern = f.cExtern;
    for (const Param& p : f.params) {
        Param q;
        q.type = CloneType(p.type.get());
        q.name = p.name;
        q.line = p.line;
        q.col = p.col;
        q.mode = p.mode;
        q.def = CloneExpr(p.def.get());
        c.params.push_back(std::move(q));
    }
    c.body = CloneStmt(f.body.get());
    c.isMethod = f.isMethod;
    c.thisMode = f.thisMode;
    c.attrs = f.attrs;
    c.isAsync = f.isAsync;
    // type parameters are not copied (an instance has none), except a method's own (round E6): a generic struct's
    // instance copies its methods, and a method with type parameters stays a template there (InstFunc drops them)
    if (f.isMethod) c.typeParams = f.typeParams;
    return c;
}
std::vector<FieldDecl> CloneFields(const std::vector<FieldDecl>& v) {
    std::vector<FieldDecl> out;
    for (const FieldDecl& f : v) {
        FieldDecl c;
        c.type = CloneType(f.type.get());
        c.name = f.name;
        c.line = f.line;
        c.col = f.col;
        c.init = CloneExpr(f.init.get());
        c.isWeak = f.isWeak;
        c.isFrom = f.isFrom;
        c.attrs = f.attrs;
        c.vis = f.vis;  // design note 75
        c.visWritten = f.visWritten;
        c.declLine = f.declLine;
        c.declCol = f.declCol;
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<PropertyDecl> CloneProps(const std::vector<PropertyDecl>& v) {
    std::vector<PropertyDecl> out;
    for (const PropertyDecl& p : v) {
        PropertyDecl c;
        c.type = CloneType(p.type.get());
        c.name = p.name;
        c.line = p.line;
        c.col = p.col;
        c.vis = p.vis;
        c.visWritten = p.visWritten;
        c.declLine = p.declLine;
        c.declCol = p.declCol;
        c.hasGet = p.hasGet;
        c.hasSet = p.hasSet;
        out.push_back(std::move(c));
    }
    return out;
}

// `$init`, the method that sets a struct's field starting values (design note 1.4 `field`, section 29): one
// `this.f = value` per field written with a starting value. Made from the declaration, so the instances of a generic
// struct get their own copy; the lowering calls it after a new value is zero-filled (TypeHasInits).
FuncDecl MakeInitMethod(const StructDecl& sd) {
    FuncDecl f;
    f.name = "$init";
    f.line = sd.line;
    f.col = sd.col;
    f.isMethod = true;
    f.thisMode = ParamMode::Ref;
    f.body = std::make_unique<Stmt>();
    f.body->kind = StmtKind::Block;
    f.body->line = sd.line;
    f.body->col = sd.col;
    for (const FieldDecl& fd : sd.fields) {
        if (!fd.init) continue;
        auto st = std::make_unique<Stmt>();
        st->kind = StmtKind::Assign;
        st->line = st->opLine = fd.line;
        st->col = st->opCol = fd.col;
        st->op = "=";
        auto self = std::make_unique<Expr>();
        self->kind = ExprKind::Name;
        self->text = "this";
        self->line = fd.line;
        self->col = fd.col;
        st->target = std::make_unique<Expr>();
        st->target->kind = ExprKind::Field;
        st->target->text = fd.name;
        st->target->line = fd.line;
        st->target->col = fd.col;
        st->target->kids.push_back(std::move(self));
        st->expr = CloneExpr(fd.init.get());
        f.body->body.push_back(std::move(st));
    }
    return f;
}

// Linux x86-64 system call numbers okay.arch.linux_x64 names (Target.cpp, OsCalls: the one table, with the other
// targets' calls beside them).
const std::map<std::string, int>& SyscallNumbers() {
    static const std::map<std::string, int> n = [] {
        std::map<std::string, int> m;
        for (const OsCall& c : OsCalls()) m[c.name] = c.x64;
        return m;
    }();
    return n;
}


struct ModScope {
    std::string name;
    int file = 0;
    std::map<std::string, int> funcs;
    std::map<std::string, int> structs;
    std::map<std::string, int> enums;            // name -> index into Program::enums
    std::map<std::string, int> consts;           // name -> index into Program::consts
    std::map<std::string, int> globals;          // name -> index into Program::globals
    std::map<std::string, int> ifaces;           // name -> index into Program::ifaces
    std::map<std::string, std::string> imports;  // alias -> module path
    std::map<std::string, int> attrs;            // `attribute name` (round E3): name -> index into the checker's attrInfos_
    std::map<std::string, int> aliases;          // `type Name = ..` (design note 116.3): name -> index into aliasInfos_
};

// The most bytes one value on the stack may take (a local, a parameter, a result, an array literal): stack frames stay
// small. A module variable may be larger (design note 60): one over this lives in memory the program maps at start.
constexpr long long kMaxArrayBytes = 1 << 20;
// The most bytes one type may take (an array type, a struct): 1 GiB.
constexpr long long kMaxTypeBytes = 1 << 30;
// A class object's header (design note 38): the strong count (8 bytes), the weak count (4), the busy word (4).
constexpr int kObjectHeader = 16;

class Checker {
public:
    Checker(Program& p, native::Target t, CheckReport* report = nullptr) : report_(report), P(p), target(t) {
        i8 = Int("signed char", 1, true);
        i16 = Int("short", 2, true);
        i32 = Int("int", 4, true);
        i64 = Int("long", 8, true);
        u8 = Int("unsigned char", 1, false);
        u16 = Int("unsigned short", 2, false);
        u32 = Int("unsigned int", 4, false);
        u64 = Int("unsigned long", 8, false);
        boolT = Make(Type::Kind::Bool, "bool", 1, 1);
        strT = Make(Type::Kind::Str, "string_view", 16, 8);
        voidT = Make(Type::Kind::Void, "void", 0, 1);
        f32T = Make(Type::Kind::Float, "float", 4, 4);
        f64T = Make(Type::Kind::Float, "double", 8, 8);
        charT = Make(Type::Kind::Char, "char", 4, 4);
    }

    void Run() {
        // An object for a C or C++ program (`--emit obj`) has no `main` of its own (the host's runs), so a program file's
        // top-level statements would never run (design note 65).
        if (P.objectMode && P.files[0]->generatedMain)
            for (const FuncDecl& f : P.files[0]->funcs)
                if (f.generated)
                    InFile(0, [&] {
                        if (P.freestanding)  // design note 123
                            Fail("OS2113", f.line, f.col,
                                 "a --freestanding program starts at the function `--entry` names, so top-level "
                                 "statements would never run: write a module file and put them in that function");
                        Fail("OS2113", f.line, f.col,
                             "an object for a C or C++ program has no main of its own, so top-level statements would "
                             "never run: put them in an `export \"C\"` function");
                    });
        // Modules: the program is file 0; the standard library after it.
        for (std::size_t i = 0; i < P.files.size(); ++i) {
            ModScope ms;
            ms.name = P.files[i]->name;
            ms.file = static_cast<int>(i);
            mods.push_back(ms);
        }
        for (std::size_t i = 0; i < P.files.size(); ++i) InFile(static_cast<int>(i), [&] { ImportsTheTargetLacks(*P.files[i]); });
        // Design note 117: each pass over the declarations goes on after a mistake in one item (Item); the next pass
        // runs only when this one found none (PassEnd), since it builds on what this one made.
        for (std::size_t i = 0; i < P.files.size(); ++i) Item(static_cast<int>(i), [&] { Declare(mods[i], *P.files[i]); });
        PassEnd();
        for (std::size_t i = 0; i < P.files.size(); ++i) Item(static_cast<int>(i), [&] { DeclareExtends(mods[i], *P.files[i]); });
        PassEnd();
        for (std::size_t i = 0; i < P.files.size(); ++i) Item(static_cast<int>(i), [&] { ResolveAttributes(mods[i], *P.files[i]); });
        PassEnd();
        // design note 122: a `const` type parameter's type is a whole-number type, checked where it is written
        for (std::size_t i = 0; i < P.files.size(); ++i)
            Item(static_cast<int>(i), [&] {
                const ModuleFile& file = *P.files[i];
                for (const StructDecl& d : file.structs) CheckConstParams(d.typeParams, mods[i]);
                for (const EnumDecl& d : file.enums) CheckConstParams(d.typeParams, mods[i]);
                for (const InterfaceDecl& d : file.interfaces) CheckConstParams(d.typeParams, mods[i]);
                for (const FuncDecl& d : file.funcs) CheckConstParams(d.typeParams, mods[i]);
                for (const StructDecl& d : file.structs)
                    for (const FuncDecl& m : d.methods) CheckConstParams(m.typeParams, mods[i]);
            });
        PassEnd();
        for (std::size_t i = 0; i < aliasInfos_.size(); ++i)  // design note 116.3: a wrong alias is an error where it is written
            if (aliasInfos_[i].decl->typeParams.empty())
                Item(ScopeOf(aliasInfos_[i].module).file,
                     [&] { AliasOf(static_cast<int>(i), {}, aliasInfos_[i].decl->line, aliasInfos_[i].decl->col); });
        PassEnd();
        for (std::size_t i = 0; i < P.structs.size(); ++i)
            if (!P.structs[i].isGeneric) Item(ScopeOf(P.structs[i].module).file, [&] { Layout(static_cast<int>(i)); });
        for (std::size_t i = 0; i < P.enums.size(); ++i)
            if (!P.enums[i].isGeneric) Item(ScopeOf(P.enums[i].module).file, [&] { LayoutEnum(static_cast<int>(i)); });
        PassEnd();
        for (std::size_t i = 0; i < P.ifaces.size(); ++i)
            if (!P.ifaces[i].isGeneric) Item(ScopeOf(P.ifaces[i].module).file, [&] { IfaceMethods(P.ifaces[i]); });
        PassEnd();
        for (std::size_t i = 0; i < P.funcs.size(); ++i)
            if (!P.funcs[i].isGeneric && P.funcs[i].classDropOf < 0) Item(P.funcs[i].file, [&] { Signature(P.funcs[i]); });
        PassEnd();
        signaturesDone = true;
        for (std::size_t i = 0; i < P.structs.size(); ++i)
            Item(ScopeOf(P.structs[i].module).file, [&] { Implements(static_cast<int>(i)); });
        PassEnd();
        for (std::size_t i = 0; i < deferredNeeds_.size(); ++i) {
            const DeferredNeed d = deferredNeeds_[i];
            Item(ScopeOf(d.module).file,
                 [&] { NeedConstraints(*d.tps, d.args, d.module, d.what, d.at, d.hasOuter ? &d.outer : nullptr); });
        }
        deferredNeeds_.clear();
        PassEnd();
        for (std::size_t i = 0; i < P.files.size(); ++i) Item(static_cast<int>(i), [&] { ExportLists(mods[i], *P.files[i]); });
        PassEnd();
        // a generic function with constraints is checked once against them (design note 2.3): an instance whose type
        // arguments are the type parameters themselves, which have only what their interfaces give (never compiled)
        for (std::size_t i = 0, n = P.funcs.size(); i < n; ++i) {
            const FuncInfo& f = P.funcs[i];
            if (!f.isGeneric || f.methodOf >= 0) continue;  // round E6: a generic method is checked in each copy
            bool constrained = false;
            for (const TypeParam& tp : f.decl->typeParams) constrained = constrained || !tp.constraints.empty();
            // design note 122: a generic with a `const` parameter is checked in each instance only (its array sizes
            // and constant arithmetic need the number)
            if (!constrained || HasConstParam(f.decl->typeParams)) continue;
            Item(f.file, [&] {
                std::vector<const Type*> args;
                InFile(f.file, [&] {
                    args = ParamTypes(f.decl->typeParams, ScopeOf(f.module));
                });
                const int inst = InstFunc(static_cast<int>(i), args, "");
                if (!P.funcs[static_cast<std::size_t>(inst)].used) P.funcs[static_cast<std::size_t>(inst)].templateCheck = true;
            });
        }
        PassEnd();
        // The prelude's print helpers and the panic function.
        ModScope& core = mods[1];
        for (const char* n : {"PrintI64", "PrintU64", "PrintBool", "PrintStr", "PrintNewline", "PanicSite", "PrintF64",
                              "PrintF32", "PrintChar"}) {
            auto it = core.funcs.find(n);
            if (it == core.funcs.end()) Fail("OS2001", 1, 1, std::string("the prelude okay.core has no ") + n);
            printFn[n] = it->second;
        }
        P.panicFn = printFn["PanicSite"];
        // design notes 38 (the leak report) and 51; StackGuardStart (the stack overflow panic) is in a Linux build only
        for (const char* n : {"ClassLeakCheck", "MainError", "StackGuardStart"}) {
            auto it = core.funcs.find(n);
            if (it != core.funcs.end()) P.preludeFn[n] = it->second;
        }
        for (const char* n : {"StrEq", "StrFind", "StrStarts", "StrEnds", "Utf8Decode", "StrCompare"}) {
            auto it = core.funcs.find(n);
            if (it == core.funcs.end()) Fail("OS2001", 1, 1, std::string("the prelude okay.core has no ") + n);
            P.preludeFn[n] = it->second;
        }
        // from here on a mistake leaves the declarations whole (design note 117): the Program can still be read
        if (report_) report_->bodiesOnly = true;
        for (std::size_t i = 0; i < P.consts.size(); ++i) Item(P.consts[i].file, [&] { EnsureConst(static_cast<int>(i)); });
        for (std::size_t i = 0; i < P.globals.size(); ++i) Item(P.globals[i].file, [&] { EnsureGlobal(static_cast<int>(i)); });
        if (P.usesMappedGlobals) {  // design note 60: main maps the memory of module variables over 1 MiB with OsMap
            ModScope& memScope = ScopeOf("okay.mem");
            auto it = memScope.funcs.find("OsMap");
            if (it == memScope.funcs.end()) Fail("OS2001", 1, 1, "okay.mem has no OsMap");
            P.preludeFn["OsMap"] = it->second;
            P.funcs[static_cast<std::size_t>(it->second)].used = true;
        }
        // `const assert(..)` at module level (design note 116.4), once every declaration is known
        for (std::size_t i = 0; i < P.files.size(); ++i)
            for (const AssertDecl& a : P.files[i]->asserts) {
                Context saved = SaveContext();
                try {
                    EnterModule(mods[i].name);
                    Item(static_cast<int>(i), [&] { ConstAssert(*const_cast<AssertDecl&>(a).cond, a.message); });
                } catch (...) {
                    RestoreContext(saved);
                    throw;
                }
                RestoreContext(saved);
            }
        // Instances of generics made while checking a body are added at the end, and checked when the loop gets there.
        // Methods of instances wait until a checked body calls them, so this goes round until nothing new is used.
        for (bool again = true; again;) {
            again = false;
            for (std::size_t i = 0; i < P.funcs.size(); ++i) {
                FuncInfo& f = P.funcs[i];
                if (f.isGeneric || f.isExtern || f.checked || (f.lazy && !f.used)) continue;
                f.checked = true;
                again = true;
                Item(f.file, [&] { InInstance(f, [&] { Body(f); }); });
            }
        }
        // values worked out by running code, and the race check, need every body whole
        if (failCount_ == 0) {
            RunCompileTimeCalls();
            ThreadsDone();
        }
        if (P.freestanding) {
            FreestandingEntry();
            return;
        }
        if (P.objectMode) return;  // an object for a C or C++ program: its `main` is the host's
        const ModuleFile& prog = *P.files[0];
        auto it = mods[0].funcs.find("main");
        if (it == mods[0].funcs.end())
            Fail("OS2014", prog.line, prog.col,
                 "nothing to run: write statements at the top of the file, or a `function main()`");
        FuncInfo& mainFn = P.funcs[static_cast<std::size_t>(it->second)];
        if (!mainFn.params.empty())
            Fail("OS2014", mainFn.decl->line, mainFn.decl->col, "`main` takes no parameters");
        if (mainFn.result != voidT && mainFn.result != i32)
            Fail("OS2014", mainFn.decl->line, mainFn.decl->col, "`main` returns int or nothing");
        // `main` may throw (design note 51): an error that leaves it ends the program through okay.core's MainError.
        if (mainFn.error && !P.preludeFn.count("MainError"))
            Fail("OS2001", mainFn.decl->line, mainFn.decl->col, "the prelude okay.core has no MainError");
        P.mainFunc = it->second;
    }

    // Run with a report (design note 117): every mistake is kept there; none is thrown.
    void RunKeeping() {
        try {
            Run();
        } catch (const Stop&) {
        } catch (const CompileError& e) {
            const bool whole = report_->bodiesOnly;
            try {
                Record(e, 0);
            } catch (const Stop&) {
            }
            report_->bodiesOnly = whole;
        }
        if (!report_->errors.empty() || failCount_ > 0) return;
        report_->bodiesOnly = false;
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

    // ---- Several mistakes per run (design note 117). With a report, a mistake in one item of a pass, one statement
    // or one function body is kept (Record) and checking goes on with the next. What depends on something that failed
    // ends quietly (Poisoned: a CompileError marked `silent`, never printed): a variable whose declaration failed, a
    // struct whose layout failed, a constant that could not be worked out, a function body with a mistake in it.
    struct Stop {};  // enough mistakes kept (kMaxErrorsKept), or a declaration pass found some: checking ends
    CheckReport* report_ = nullptr;
    int failCount_ = 0;                // the statements, items and bodies that failed so far (quiet ones too)
    std::set<std::string> poisoned_;   // names of the function being checked whose declaration failed
    const FuncInfo* instFn_ = nullptr; // the function InInstance is in (its "(in F<int>, used at ..)" note)
    [[noreturn]] static void Poisoned() {
        CompileError e("", 0, 0, "depends on an earlier mistake");
        e.silent = true;
        throw e;
    }
    static CompileError WithMessage(const CompileError& e, const std::string& message) {
        CompileError again(e.code, e.line, e.col, message);
        again.file = e.file;
        again.silent = e.silent;
        again.note = e.note;
        again.fix = e.fix;
        again.fixOf = e.fixOf;
        return again;
    }
    void Record(const CompileError& e, int file) {
        ++failCount_;
        // what was being laid out or worked out when the mistake came is not "in progress" any more: it failed
        for (StructInfo& si : P.structs)
            if (si.state == 1) si.state = 3;
        for (EnumInfo& en : P.enums)
            if (en.state == 1) en.state = 3;
        for (IfaceInfo& ii : P.ifaces)
            if (ii.state == 1) ii.state = 3;
        for (ConstInfo& c : P.consts)
            if (c.state == 1) c.state = 3;
        for (GlobalInfo& g : P.globals)
            if (g.state == 1) g.state = 3;
        if (e.silent) return;
        const int f = e.file >= 0 ? e.file : file;
        // one mistake per place (a generic's body is checked once against its constraints and once per copy), and one
        // per message inside copies of generics (the same missing method, met in two of a library type's methods)
        const std::string text = e.what();
        const std::size_t in = text.find(" (in ");
        for (const CompileError& have : report_->errors) {
            if (have.file == f && have.line == e.line && have.col == e.col) return;
            const std::string was = have.what();
            if (in != std::string::npos && have.code == e.code && was.compare(0, in + 5, text, 0, in + 5) == 0) return;
        }
        report_->errors.push_back(e);
        report_->errors.back().file = f;
        if (static_cast<int>(report_->errors.size()) >= kMaxErrorsKept) throw Stop{};
    }
    // One item of a pass (a file's declarations, one struct's layout, one function's signature or body).
    template <class Fn>
    void Item(int file, Fn run) {
        if (!report_) {
            InFile(file, run);
            return;
        }
        try {
            InFile(file, run);
        } catch (const CompileError& e) {
            Record(e, file);
            ResetContext();
        }
    }
    void PassEnd() {
        if (failCount_ > 0) throw Stop{};
    }
    // After a mistake that left a function body from deep inside: nothing is being checked.
    void ResetContext() {
        EnterModule(mods[0].name);
        mod = nullptr;
        frames.clear();
        deferDepth_ = 0;
        defers_.clear();
        deferSets_.clear();
        ctorFields_.clear();
        ctorFn_ = nullptr;
        instFn_ = nullptr;
        metaItems_.clear();
        viewLoops_.clear();
        pointerLoopReads_.clear();
        ClearTransient();
    }
    // What one statement sets while it is checked and clears when it is done.
    void ClearTransient() {
        topTarget_ = nullptr;
        thisFieldBase_ = false;
        bindAt_ = nullptr;
        bindRoot_ = -1;
        bindViews_.clear();
        returning_ = false;
        awaitAt_ = nullptr;
        discardAt_ = nullptr;
        lambdaHint_ = nullptr;
        taskArg_ = nullptr;
        scopedViews_ = false;
        visiting_.clear();
    }

    // ---- "Did you mean" (design note 117): a mistake about a word that is not known, with the one known name that
    // is clearly the closest (Diag.hpp, ClosestName) as a second line of the report. The first line stays as it was.
    [[noreturn]] void FailMeant(const char* code, int line, int col, const std::string& msg, const std::string& word,
                                const std::vector<std::string>& names) {
        CompileError e(code, line, col, msg);
        const std::string best = ClosestName(word, names);
        if (!best.empty()) {
            e.note = "did you mean `" + best + "`?";
            e.fix = best;
            e.fixOf = word;
        }
        throw e;
    }
    template <class Map>
    static void AddNames(const Map& m, std::vector<std::string>& out) {
        for (const auto& kv : m)
            if (kv.first.find_first_of(".$< ") == std::string::npos) out.push_back(kv.first);
    }
    // The names a plain word could have meant here: locals, the module's own names, the prelude's functions, imports.
    std::vector<std::string> NamesHere() const {
        std::vector<std::string> out;
        if (!report_ || !mod) return out;
        for (const auto& sc : scopes) AddNames(sc, out);
        for (const LambdaFrame& fr : frames)
            for (const auto& sc : fr.outside.scopes) AddNames(sc, out);
        AddNames(mod->consts, out);
        AddNames(mod->globals, out);
        AddNames(mod->funcs, out);
        AddNames(mod->structs, out);
        AddNames(mod->enums, out);
        AddNames(mod->imports, out);
        if (mods.size() > 1 && mod != &mods[1])
            for (const auto& kv : mods[1].funcs)
                if (P.funcs[static_cast<std::size_t>(kv.second)].decl && P.funcs[static_cast<std::size_t>(kv.second)].decl->isPublic &&
                    kv.first.find_first_of(".$< ") == std::string::npos)
                    out.push_back(kv.first);
        for (const char* w : {"print", "panic", "true", "false", "None", "this"}) out.push_back(w);
        return out;
    }
    // The type names a word could have meant in module `ms`.
    std::vector<std::string> TypeNamesIn(const ModScope& ms) const {
        std::vector<std::string> out;
        if (!report_) return out;
        for (const ModScope* m : {&ms, mods.size() > 1 ? &mods[1] : &ms}) {
            AddNames(m->structs, out);
            AddNames(m->enums, out);
            AddNames(m->ifaces, out);
        }
        if (bind)
            for (const auto& kv : *bind) out.push_back(kv.first);
        for (const char* w : {"int", "long", "short", "char", "bool", "float", "double", "string", "string_view", "void",
                              "List", "Map", "Box", "Optional"})
            out.push_back(w);
        return out;
    }
    // What module `ms` gives its importers.
    std::vector<std::string> ModuleNames(const ModScope& ms) const {
        std::vector<std::string> out;
        if (!report_) return out;
        AddNames(ms.funcs, out);
        AddNames(ms.consts, out);
        AddNames(ms.globals, out);
        AddNames(ms.structs, out);
        AddNames(ms.enums, out);
        if (ms.name == "okay.math")  // the compiler's own okay.math calls
            for (const char* w : {"Sqrt", "Floor"}) out.push_back(w);
        return out;
    }
    std::vector<std::string> MemberNames(const StructInfo& si, bool fields, bool methods) const {
        std::vector<std::string> out;
        if (!report_) return out;
        if (fields)
            for (const FieldInfo& f : si.fields) out.push_back(f.name);
        if (methods) AddNames(si.methods, out);
        return out;
    }
    std::vector<std::string> CaseNames(const EnumInfo& en) const {
        std::vector<std::string> out;
        if (!report_) return out;
        for (const VariantInfo& v : en.variants) out.push_back(v.name);
        return out;
    }

    Program& P;
    native::Target target;  // the machine the program is for (Target.hpp)
    const Type *i8, *i16, *i32, *i64, *u8, *u16, *u32, *u64, *boolT, *strT, *voidT, *f32T, *f64T, *charT;
    std::map<const Type*, const Type*> ptrs;
    std::map<const Type*, const Type*> slices;
    std::map<const Type*, const Type*> readOnlySlices;   // `const T[]` (design note 210)
    std::map<std::pair<const Type*, long long>, const Type*> arrays;
    std::map<std::tuple<std::vector<const Type*>, const Type*, const Type*>, const Type*> funcTypes;
    std::map<std::tuple<std::vector<const Type*>, const Type*, const Type*>, const Type*> cFuncTypes;
    std::vector<ModScope> mods;
    std::map<std::string, int> printFn;
    bool signaturesDone = false;
    std::set<std::string> symbols;
    // The type parameters of the generic instance being worked on (its struct's, enum's or function's), or null.
    const std::map<std::string, const Type*>* bind = nullptr;
    const Type* selfT_ = nullptr;  // `Self` in an interface's method list (SelfPlaceholder; round E2)
    std::map<std::string, std::string> cSymbols;  // C names of export "C" / extern "C" functions: where each is

    // The function being checked.
    FuncInfo* fn = nullptr;
    ModScope* mod = nullptr;
    std::vector<std::map<std::string, int>> scopes;
    struct Flow {
        std::vector<char> set;  // per variable: set on every path to here
        // per variable: where its value moved out on some path to here (line, column; line 0: not moved)
        std::vector<std::pair<int, int>> moved;
        bool dead = false;      // no path reaches here (after `return`)
    } flow;
    // Inside a constructor: its struct's fields that need cleanup and cannot start as zeros (an `fs.File`, whose zero
    // handle is standard input), each with a hidden variable that is set once the field holds a value on every path
    // (design note 22.1, "Fields a constructor sets"). Empty elsewhere.
    std::map<std::string, int> ctorFields_;
    std::map<std::string, std::string> ctorWhy_;  // why each of them cannot start as zeros (Zeroable's words)
    const FuncInfo* ctorFn_ = nullptr;
    const Expr* topTarget_ = nullptr;  // the place a plain `=` sets, while its target is checked (it is not read)
    bool thisFieldBase_ = false;       // `this` is checked as the base of `this.field` (not used as a whole)
    int unsafeDepth = 0;
    std::vector<ConstInfo> localConsts;  // the function's `const` statements; a scope maps a name to -2 - index
    // What `break` and `continue` leave: the flows at each of them, merged where the loop or switch ends.
    struct LoopCtx {
        bool isSwitch = false;
        std::string label;  // the loop's name (`rows: for ..`), or empty (design note 116.2)
        std::vector<Flow> breaks;
        std::vector<Flow> continues;
    };
    std::vector<LoopCtx> loops;
    // The loop just pushed on `loops` takes its statement's name; a loop around it with that name is OS2260 (the
    // inner one would hide it from `break name`).
    // A loop the checker makes in place of the written one (`for i in a..b`, a walk with Next(), a query's loop)
    // keeps its name.
    static void NameFrom(Stmt& made, const Stmt& written) {
        made.label = written.label;
        made.labelLine = written.labelLine;
        made.labelCol = written.labelCol;
    }
    void NameLoop(const Stmt& s) {
        if (s.label.empty()) return;
        for (std::size_t i = 0; i + 1 < loops.size(); ++i)
            if (loops[i].label == s.label)
                Fail("OS2260", s.labelLine, s.labelCol,
                     "a loop around this one is already named `" + s.label + "`: give this loop another name");
        loops.back().label = s.label;
    }
    // The `try { } catch (E e)` blocks around the statement being checked (design note 35), innermost last: the error
    // type their `try` calls and `throw`s must give, and the flow at each of those (merged where the catch starts).
    struct TryCtx {
        const Type* error = nullptr;  // the first `catch`'s type
        std::vector<Flow> fails;
        std::vector<const Type*> errors;     // every `catch`'s type, in order (design note 211: several clauses)
        std::vector<const Type*> failTypes;  // the error type of each entry of `fails`
    };
    // The type a `try` block's clause takes for an error `err`: its own when one catches it, else the first (the one
    // the messages and `Case(from E e)` are worked out against).
    const Type* TryWant(const Type* err) const {
        const TryCtx& t = tries.back();
        for (const Type* e : t.errors) if (e == err) return e;
        return t.error;
    }
    std::string TryCatches() const {
        std::string out;
        for (std::size_t i = 0; i < tries.back().errors.size(); ++i) out += (i ? ", " : "") + tries.back().errors[i]->name;
        return out;
    }
    std::vector<TryCtx> tries;
    // Round E8 (`defer`): the `defer`s of the blocks around the statement being checked, oldest first, with the variables
    // each uses (they cannot move until it has run); and, while a deferred statement is checked (deferDepth_ > 0), the
    // variables from outside it that it uses (firstVar: the first variable declared inside it), innermost last.
    struct DeferUse {
        std::set<int> vars;
        int line = 0;
    };
    struct DeferSet {
        std::set<int> vars;
        int firstVar = 0;
    };
    std::vector<DeferUse> defers_;
    std::vector<DeferSet> deferSets_;
    int deferDepth_ = 0;
    // Lambdas being checked (section 29), outermost first: each keeps the context around it and the names it captures.
    struct LambdaFrame;
    std::vector<LambdaFrame> frames;
    std::set<std::string> propertyNames_;  // design note 75: every property's name (most names are not one: no lookups)
    // The `is` test being checked that may name what it finds (`if (x is Circle c)`, `while (x is Has(v))`): a test of
    // an `if` or `while` condition or of an `if` used as a value, alone or joined by `&&` (round E1); null elsewhere.
    const Expr* bindAt_ = nullptr;
    bool bindFirst_ = false;  // bindAt_ is the first test of its condition (what it looks at lives to the end)
    int optTempl_ = -2;       // okay.core's Optional (its index in Program::enums), worked out on first use
    int bindRoot_ = -1;       // the local variable the value a pattern is tested on is in (its names point into it)
    std::vector<int> bindViews_;  // round E5: what that value looks into (a name a pattern gives looks into it too)
    bool returning_ = false;  // the value being consumed is a `return`'s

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
    // The type of a `weak` field that refers to class `cls` (design note 38): one word, read as `cls?`.
    std::map<const Type*, const Type*> weaks;
    const Type* WeakOf(const Type* cls) {
        auto it = weaks.find(cls);
        if (it != weaks.end()) return it->second;
        const Type* t = Make(Type::Kind::Weak, "weak " + cls->name, 8, 8);
        const_cast<Type*>(t)->elem = cls;
        weaks[cls] = t;
        return t;
    }
    // Whether t is `C?` for a class C (okay.core's Optional of a class).
    bool OptionalClass(const Type* t, int line, int col) {
        if (t->kind != Type::Kind::Enum) return false;
        const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
        return en.targs.size() == 1 && en.targs[0]->isClass && OptionalOf(en.targs[0], line, col) == t;
    }
    // `T?` (okay.core's Optional<T>), laid out.
    const Type* OptionalOf(const Type* t, int line, int col) {
        int opt = FindNamed("Optional", ScopeOf("okay.core"), kFindEnum, line, col);
        if (opt < 0) Fail("OS2001", line, col, "okay.core has no Optional");
        const Type* r = InstEnum(opt, {t});
        LayoutEnum(r->enumId);
        return r;
    }

    // "int" with [3] gives "int[3]"; with [2] on "int[3]" gives "int[2][3]": the new size goes next to the base type.
    static std::string WithDim(const std::string& elem, const std::string& dim) {
        int angle = 0;
        std::size_t at = elem.size();
        for (std::size_t i = 0; i < elem.size(); ++i) {
            if (elem[i] == '<') ++angle;
            else if (elem[i] == '>') --angle;
            else if (elem[i] == '[' && angle == 0) {
                at = i;
                break;
            }
        }
        return elem.substr(0, at) + dim + elem.substr(at);
    }
    const Type* ArrayOf(const Type* elem, long long n) {
        auto key = std::make_pair(elem, n);
        auto it = arrays.find(key);
        if (it != arrays.end()) return it->second;
        const Type* t = Make(Type::Kind::Array, WithDim(elem->name, "[" + std::to_string(n) + "]"),
                             static_cast<int>(n * elem->size), elem->align);
        const_cast<Type*>(t)->elem = elem;
        const_cast<Type*>(t)->count = n;
        arrays[key] = t;
        return t;
    }
    const Type* SliceOf(const Type* elem) {
        auto it = slices.find(elem);
        if (it != slices.end()) return it->second;
        const Type* t = Make(Type::Kind::Slice, WithDim(elem->name, "[]"), 16, 8);
        const_cast<Type*>(t)->elem = elem;
        slices[elem] = t;
        return t;
    }
    // `const T[]` (design note 210): a slice whose items are only read; laid out and lowered as `T[]`. A `T[]`, an
    // array and a constant array may be given where one is wanted; it is given on only where a read-only slice is.
    const Type* ReadOnlySliceOf(const Type* elem) {
        auto it = readOnlySlices.find(elem);
        if (it != readOnlySlices.end()) return it->second;
        const Type* t = Make(Type::Kind::Slice, "const " + WithDim(elem->name, "[]"), 16, 8);
        const_cast<Type*>(t)->elem = elem;
        const_cast<Type*>(t)->readOnly = true;
        readOnlySlices[elem] = t;
        return t;
    }
    // A slice points into another value, so (until the borrow rules of stage 5) one may only be a local variable or
    // a parameter: never a field, an array element, a variable of the module, or a result.
    // A function type (section 29): one Type per list of parameter types and result. With `c`, a C function pointer
    // type (design note 41): `extern "C" (T, U) => R`, 8 bytes, the address of code that follows the target's C calling
    // convention (an OkayScript function value is 16: code and captures).
    const Type* FuncOf(const std::vector<const Type*>& params, const Type* result, bool c = false, const Type* error = nullptr) {
        auto key = std::make_tuple(params, result, error);
        auto& types = c ? cFuncTypes : funcTypes;
        auto it = types.find(key);
        if (it != types.end()) return it->second;
        std::string name = c ? "extern \"C\" (" : "(";
        for (std::size_t i = 0; i < params.size(); ++i) name += (i ? ", " : "") + params[i]->name;
        name += ") => " + result->name;
        if (error) name += " throws " + error->name;
        auto t = std::make_unique<Type>();
        t->kind = c ? Type::Kind::CFunc : Type::Kind::Func;
        t->name = name;
        t->size = c ? 8 : 16;
        t->align = 8;
        t->fparams = params;
        t->fresult = result;
        t->ferror = error;
        const Type* r = t.get();
        P.typeStore.push_back(std::move(t));
        types[key] = r;
        return r;
    }
    // ---- round E6 (X12): lambda specialization
    // The type of the lambda (or named function) `fnId` where the function type `plain` is wanted: one per function.
    std::map<int, const Type*> lambdaTypes_;
    int lambdaInsts_ = 0;
    const Type* LambdaTypeOf(int fnId, const Type* plain, bool env) {
        auto it = lambdaTypes_.find(fnId);
        if (it != lambdaTypes_.end()) return it->second;
        auto t = std::make_unique<Type>(*plain);
        t->lambdaFn = fnId;
        t->fnEnv = env;
        t->plainFn = plain;
        t->cleanup = -1;
        const Type* r = t.get();
        P.typeStore.push_back(std::move(t));
        lambdaTypes_[fnId] = r;
        return r;
    }
    // The lambda type of the argument `a` given where the plain function type `pt` is wanted: a lambda written there (not
    // `own`), a function named there, or a value that already has a lambda type of pt; else null.
    const Type* LambdaTypeFor(const Expr& a, const Type* pt) {
        if (!a.ty || pt->kind != Type::Kind::Func || pt->plainFn) return nullptr;
        if (a.ty->plainFn == pt) return a.ty;
        if (a.ty != pt) return nullptr;
        if (a.kind == ExprKind::Lambda && !a.owning && a.callee >= 0) return LambdaTypeOf(a.callee, pt, true);
        if (a.kind == ExprKind::Name && a.builtin == kFuncName && a.callee >= 0) return LambdaTypeOf(a.callee, pt, false);
        return nullptr;
    }
    // Whether a copy of g can be made for the lambdas it is given: a body of this program's own, kept unchecked.
    static bool Specializable(const FuncInfo& g) {
        return g.pristine && !g.isGeneric && !g.isExtern && !g.cAbi && !g.isLambda && g.classDropOf < 0 && g.closureOf < 0 &&
               g.boxDropOf < 0 && !g.decl->cExport;
    }
    // A call of g (`first`: 1 for a method, whose arguments start after `this`) whose arguments of a function type are
    // lambdas (or named functions, or values of a lambda type) calls a copy of g made for them, in which each call of
    // such a parameter is a direct call that OkayCodegen can inline: `Count(xs, (x) => x > 3)` costs what the loop
    // written by hand costs. One copy per function and list of lambdas; g itself stays for function values.
    std::map<std::pair<int, std::vector<std::pair<int, const Type*>>>, int> specials_;
    int Specialize(Expr& e, int idx, std::size_t first) {
        const FuncInfo& g0 = P.funcs[static_cast<std::size_t>(idx)];
        if (!Specializable(g0) || e.spawn) return idx;
        std::vector<std::pair<int, const Type*>> over;
        for (std::size_t i = 0; i + 1 < e.kids.size() && first + i < g0.params.size(); ++i) {
            const std::size_t p = first + i;
            if (g0.modes[p] != ParamMode::Read) continue;
            Expr& a = *e.kids[i + 1];
            if (a.defaultArg) continue;
            if (const Type* lt = LambdaTypeFor(a, g0.params[p])) {
                over.push_back({static_cast<int>(p), lt});
                a.ty = lt;
            }
        }
        if (over.empty()) return idx;
        auto key = std::make_pair(idx, over);
        auto it = specials_.find(key);
        if (it != specials_.end()) return it->second;
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(idx)];
        auto decl = std::make_shared<FuncDecl>(CloneFunc(*g.pristine));
        decl->typeParams.clear();
        FuncInfo fi;
        fi.name = g.name;
        fi.display = g.display;
        fi.module = g.module;
        fi.file = g.file;
        fi.decl = decl.get();
        fi.ownDecl = decl;
        fi.isUnsafe = g.isUnsafe;
        fi.tbind = g.tbind;
        fi.methodOf = g.methodOf;
        fi.defaultOf = g.defaultOf;
        fi.usedAt = g.usedAt.empty() ? Where(e) : g.usedAt;
        fi.originText = g.originText;
        fi.originFile = g.originFile;
        fi.originLine = g.originLine;
        fi.originCol = g.originCol;
        fi.paramOverride = over;
        fi.specialOf = idx;
        fi.symbol = UniqueSymbol(g.symbol + "$" + std::to_string(specials_.size() + 1));
        int id = static_cast<int>(P.funcs.size());
        P.funcs.push_back(std::move(fi));
        specials_[key] = id;
        FuncInfo& f = P.funcs[static_cast<std::size_t>(id)];
        InFile(f.file, [&] { InInstance(f, [&] { Signature(f); }); });
        return id;
    }
    // What a C function pointer's parameters and result may be (design note 41): values that travel in one register of
    // either class on every target. Structs are not yet (an AAPCS64 HFA or x8 result needs a stub per call site).
    static bool CPointerValue(const Type* t) {
        return t->kind == Type::Kind::Int || t->kind == Type::Kind::Float || t->kind == Type::Kind::Bool ||
               t->kind == Type::Kind::Ptr || t->kind == Type::Kind::CFunc;
    }
    // Design note 116.6: nothing can be read, written or stepped over through a `ptr<void>`, since what it points at has
    // no type and so no size: OS2263, naming what was tried.
    void NotThroughVoid(const Type* t, int line, int col, const std::string& what) {
        if (t->kind == Type::Kind::Ptr && t->elem == voidT)
            Fail("OS2263", line, col,
                 what + " needs to know what the pointer points at, and a `ptr<void>` does not say: convert it first "
                 "(`p as ptr<T>`)");
    }
    void NeedCPointerValue(const Type* t, int line, int col) {
        if (!CPointerValue(t))
            Fail("OS2041", line, col,
                 "a C function pointer's parameters and result are numbers, bools, pointers or C function pointers, "
                 "found " + t->name + " (structs are not done yet)");
    }
    static bool ContainsSlice(const Type* t) {
        if (t->kind == Type::Kind::Slice) return true;
        return t->kind == Type::Kind::Array && ContainsSlice(t->elem);
    }

    // A okay.sync Guard or ReadGuard (or an array of them): it points into its Mutex or RwLock, so it stays in the
    // function that locked (design note 30.2): no result, field, or type argument outside okay.sync may hold one (OS2088).
    bool ContainsGuard(const Type* t) const {
        if (t->kind == Type::Kind::Array) return ContainsGuard(t->elem);
        if (t->kind != Type::Kind::Struct) return false;
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        if (si.templ < 0 || si.module != "okay.sync") return false;
        const std::string& n = P.structs[static_cast<std::size_t>(si.templ)].name;
        return n == "Guard" || n == "ReadGuard";
    }
    // An okay.sync Mutex, or a struct or array that holds one (not through a class object or a List: those are
    // reached through a reference, not stored in place).
    bool ContainsMutex(const Type* t, int depth = 0) const {
        if (!t || depth > 16) return false;
        if (t->kind == Type::Kind::Array) return ContainsMutex(t->elem, depth + 1);
        if (t->kind != Type::Kind::Struct || t->isClass) return false;
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        if (si.templ >= 0 && si.module == "okay.sync" && P.structs[static_cast<std::size_t>(si.templ)].name == "Mutex")
            return true;
        if (si.templ >= 0 && IsLibraryModule(P.structs[static_cast<std::size_t>(si.templ)].module)) return false;
        for (const FieldInfo& f : si.fields)
            if (ContainsMutex(f.type, depth + 1)) return true;
        return false;
    }
    bool IsSyncMethod(const FuncInfo& g, const char* type, const char* name) const {
        if (g.name != name || g.methodOf < 0) return false;
        const StructInfo& si = P.structs[static_cast<std::size_t>(g.methodOf)];
        return si.templ >= 0 && si.module == "okay.sync" && P.structs[static_cast<std::size_t>(si.templ)].name == type;
    }
    bool IsMutexLock(const FuncInfo& g) const { return IsSyncMethod(g, "Mutex", "Lock"); }
    // An Atomic's Load cannot take Release or AcqRel, its Store not Acquire or AcqRel (okay.sync panics on them while
    // running); an order written as a constant case is refused here instead.
    void AtomicOrderCheck(const Expr& call, const FuncInfo& g) {
        const bool load = IsSyncMethod(g, "Atomic", "Load");
        const bool store = !load && IsSyncMethod(g, "Atomic", "Store");
        if (!load && !store) return;
        const Expr* order = call.kids.empty() ? nullptr : call.kids.back().get();
        if (!order || !order->ty || order->ty->kind != Type::Kind::Enum) return;
        long long v = -1;
        if (order->kind == ExprKind::Field && order->variant >= 0) v = order->variant;
        else if (order->isConst) v = order->value;
        if (v < 0) return;
        const auto& cases = P.enums[static_cast<std::size_t>(order->ty->enumId)].variants;
        if (static_cast<std::size_t>(v) >= cases.size()) return;
        const std::string& c = cases[static_cast<std::size_t>(v)].name;
        if (load && (c == "Release" || c == "AcqRel"))
            FailAt("OS2086", *order, "an Atomic load cannot take Order." + c + " (a load only acquires): use Order.Acquire, "
                                     "Order.SeqCst or Order.Relaxed");
        if (store && (c == "Acquire" || c == "AcqRel"))
            FailAt("OS2086", *order, "an Atomic store cannot take Order." + c + " (a store only releases): use Order.Release, "
                                     "Order.SeqCst or Order.Relaxed");
    }
    // UH-2 (design note 30.6): `Lock()` gives a Guard that points into its Mutex, so the Mutex must be a place that
    // outlives the Guard: not a temporary (it ends with the statement, before or while the Guard is used), and not a
    // field of an object of a class that is not `shareable` (another reference to the object could replace it).
    void MutexLockCheck(const Expr& call) {
        if (call.kids.empty() || call.kids[0]->kind != ExprKind::Field || call.kids[0]->kids.empty()) return;
        const Expr& recv = *call.kids[0]->kids[0];
        if (IsTemporary(recv))
            FailAt("OS2088", recv, "`Lock()` on a temporary Mutex: the Mutex ends with this statement while its Guard still "
                                   "points into it; keep the Mutex in a variable first (`var m = ..`, then `m.Lock()`)");
        for (const Expr* e = &recv; e;) {
            if (e->kind == ExprKind::Field || e->kind == ExprKind::Index) {
                if (e->kids.empty() || !e->kids[0]) return;
                const Type* bt = e->kids[0]->ty;
                if (bt && bt->isClass && !bt->shareable)
                    FailAt("OS2088", recv, "`Lock()` on a Mutex inside an object of class " + bt->name + ", which is not "
                                           "`shareable`: another reference to the object could replace the Mutex while its "
                                           "Guard holds the lock; write `shareable class` (its fields are then fixed), or "
                                           "keep the Mutex in a struct or a variable");
                e = e->kids[0].get();
            } else if (e->kind == ExprKind::Call && e->refPlace && !e->kids.empty() && e->kids[0]->kind == ExprKind::Field &&
                       !e->kids[0]->kids.empty()) {
                e = e->kids[0]->kids[0].get();
            } else {
                return;
            }
        }
    }
    // The local variables the Mutex of a Guard value `e` is inside (UH-3).
    void GuardRoots(const Expr& e, std::vector<int>& out) {
        if (e.kind == ExprKind::Call && e.callee >= 0 && e.builtin == kNoBuiltin &&
            IsMutexLock(P.funcs[static_cast<std::size_t>(e.callee)]) && !e.kids.empty() &&
            e.kids[0]->kind == ExprKind::Field && !e.kids[0]->kids.empty()) {
            for (const Expr* r = e.kids[0]->kids[0].get(); r;) {
                if (r->kind == ExprKind::Name) {
                    if (r->var >= 0 && r->global < 0) {
                        AddRoot(out, r->var);
                        const VarInfo& vi = fn->vars[static_cast<std::size_t>(r->var)];
                        if (vi.lentFrom >= 0) AddRoot(out, vi.lentFrom);  // a `ref` local or a pattern name inside it
                    }
                    return;
                }
                if ((r->kind == ExprKind::Field || r->kind == ExprKind::Index) && !r->kids.empty()) r = r->kids[0].get();
                else if (r->kind == ExprKind::Call && r->refPlace && !r->kids.empty() &&
                         r->kids[0]->kind == ExprKind::Field && !r->kids[0]->kids.empty())
                    r = r->kids[0]->kids[0].get();
                else return;
            }
            return;
        }
        if (e.kind == ExprKind::IfExpr || e.kind == ExprKind::MatchExpr || e.kind == ExprKind::Coalesce)
            for (const auto& k : e.kids)
                if (k) GuardRoots(*k, out);
    }
    // The place `place` (inside local variable v, or a module variable when v < 0) is replaced, moved or lent with
    // `ref`: refused when it holds a Mutex whose Guard lives (UH-3), and always for a module variable's Mutex, which
    // any function or thread may have locked.
    void GuardPlaceChanged(const Expr* place, int v, int line, int col) {
        if (!fn) return;
        if (place && place->ty && !ContainsMutex(place->ty) && place->kind != ExprKind::Name) return;
        if (place && v < 0) {
            const Expr* r = place;
            while (r && (r->kind == ExprKind::Field || r->kind == ExprKind::Index) && !r->kids.empty()) {
                if (r->kids[0]->ty && (r->kids[0]->ty->isClass || r->kids[0]->ty->kind == Type::Kind::Ptr)) return;
                r = r->kids[0].get();
            }
            if (r && r->kind == ExprKind::Name && r->global >= 0 && place->ty && ContainsMutex(place->ty))
                Fail("OS2088", line, col,
                     "`" + PlaceText(*place) + "` holds a Mutex in a module variable: it cannot be replaced or lent with "
                     "`ref`, since any function or thread may hold a Guard of it (its lock and data); change what it "
                     "holds through Lock()");
            return;
        }
        if (v < 0) return;
        if (place && place->ty && !ContainsMutex(place->ty)) return;
        if (!place && !ContainsMutex(fn->vars[static_cast<std::size_t>(v)].type)) return;
        for (std::size_t i = 0; i < fn->vars.size(); ++i) {
            const VarInfo& g = fn->vars[i];
            if (std::find(g.guardOf.begin(), g.guardOf.end(), v) == g.guardOf.end()) continue;
            if (!InScope(static_cast<int>(i)) || !IsSet(static_cast<int>(i)) || MovedAt(static_cast<int>(i)).first) continue;
            Fail("OS2088", line, col,
                 "`" + fn->vars[static_cast<std::size_t>(v)].name + "` is replaced, moved or lent with `ref` while the "
                 "Guard `" + g.name + "` (line " + std::to_string(g.line) + ") holds the lock of a Mutex inside it: the "
                 "Guard would unlock and reach a Mutex that is gone; end the Guard first (lock in a block of its own)");
        }
    }
    void GuardStays(const Type* t, const std::string& where, int line, int col) {
        if (ContainsGuard(t))
            Fail("OS2088", line, col,
                 where + " cannot hold " + A(t->name) + ": a Guard points into its Mutex, so it stays in the function " +
                     "that called Lock (keep it in a local variable there)");
    }

    // ---- constants known while compiling (design note 3.2: array sizes, `const`, `case`)
    // An array size: whole-number arithmetic over literals and constants.
    i128 SizeConst(const Expr& e, const ModScope& ms) {
        switch (e.kind) {
        case ExprKind::Int: {
            i128 v = 0;
            for (char c : e.text) {
                v = v * 10 + (c - '0');
                if (v > (static_cast<i128>(1) << 64)) FailAt("OS2003", e, e.text + " does not fit in unsigned long");
            }
            return v;
        }
        case ExprKind::Name: {
            int raw = Lookup(e.text);
            auto notText = [&](const ConstInfo& c) {  // design note 150
                if (c.isText) FailAt("OS2020", e, "`" + e.text + "` is a text constant: " + sizeWhat_ + " is a whole number");
                return c.value;
            };
            if (raw <= -2) return notText(localConsts[static_cast<std::size_t>(-2 - raw)]);
            if (raw == -1)
                if (const Type* cv = ConstParamValue(e.text)) {  // a `const` type parameter (note 122)
                    if (!cv->elem->IsInt())  // note 123: a `const bool` or `const char` one
                        FailAt("OS2020", e, "`" + e.text + "` is " + A(cv->elem->name) + " (a `const " + cv->elem->name +
                                                "` type parameter), not a whole number: " + sizeWhat_ + " is a whole number");
                    return cv->cvalue;
                }
            auto it = ms.consts.find(e.text);
            if (raw == -1 && it != ms.consts.end()) {
                EnsureConst(it->second);
                return notText(P.consts[static_cast<std::size_t>(it->second)]);
            }
            FailAt("OS2020", e, "`" + e.text + "` is not a constant: " + sizeWhat_ + " is known while compiling");
        }
        case ExprKind::Field:
            if (const ConstInfo* q = QualConst(e, true)) {
                if (q->isText) FailAt("OS2020", e, "`" + e.text + "` is a text constant: " + sizeWhat_ + " is a whole number");
                return q->value;
            }
            break;
        case ExprKind::Unary:
            if (e.op == "-") return -SizeConst(*e.kids[0], ms);
            break;
        case ExprKind::Binary: {
            i128 a = SizeConst(*e.kids[0], ms);
            i128 b = SizeConst(*e.kids[1], ms);
            const std::string& op = e.op;
            if ((op == "/" || op == "%") && b == 0) FailAt("OS2015", *e.kids[1], "division by zero");
            if ((op == "<<" || op == ">>") && (b < 0 || b > 62)) FailAt("OS2015", *e.kids[1], "shift by " + Dec(b) + " is too far");
            if (op == "+") return a + b;
            if (op == "-") return a - b;
            if (op == "*") return a * b;
            if (op == "/") return a / b;
            if (op == "%") return a % b;
            if (op == "&") return a & b;
            if (op == "|") return a | b;
            if (op == "^") return a ^ b;
            if (op == "<<") return a * (static_cast<i128>(1) << static_cast<int>(b));
            if (op == ">>") return a >> static_cast<int>(b);
            break;
        }
        case ExprKind::Call:
            // `SizeOf<T>()` and `AlignOf<T>()` (design note 150): constants, so an array size may be one directly
            if (AsksMeta(e) || (e.kids.size() == 1 && e.kids[0]->kind == ExprKind::Name && e.kids[0]->typeArgs.size() == 1 &&
                                (e.kids[0]->text == "SizeOf" || e.kids[0]->text == "AlignOf") && Lookup(e.kids[0]->text) == -1)) {
                // round E4: `meta.Count<T>()`, answered while compiling
                std::unique_ptr<Expr> c = CloneExpr(&e);
                Check(*c, u64);
                if (c->isConst) return c->value;
            }
            break;
        default: break;
        }
        FailAt("OS2020", e, sizeWhat_ + " is a whole number known while compiling: a literal, a `const`, or arithmetic on them");
    }
    std::string sizeWhat_ = "an array size";  // what SizeConst's messages call the number (design note 122)

    // ---- `const` type parameters (design note 122): `struct Fixed<T, const unsigned long N> { T[N] items }`.
    // A number given for one is a Value type (Check.hpp), one per declared type and number, so `Fixed<int, 4>` written
    // twice is one instance and `Fixed<int, 2 + 2>` the same one. In the instance N reads as a typed constant.
    std::map<std::pair<const Type*, i128>, const Type*> constArgs_;
    const Type* ConstArgOf(const Type* t, i128 v) {
        auto key = std::make_pair(t, v);
        auto it = constArgs_.find(key);
        if (it != constArgs_.end()) return it->second;
        auto c = std::make_unique<Type>();
        c->kind = Type::Kind::Value;
        c->elem = t;
        c->cvalue = v;
        c->name = ConstValueText(t, v);
        const Type* out = c.get();
        P.typeStore.push_back(std::move(c));
        constArgs_[key] = out;
        return out;
    }
    // A `const` type argument as it is written: `4`, `true`, `'a'` (design note 123: a character outside printable
    // ASCII, or a quote or backslash, as `'\u{..}'`).
    static std::string ConstValueText(const Type* t, i128 v) {
        if (t->kind == Type::Kind::Bool) return v ? "true" : "false";
        if (t->IsChar()) {
            if (v >= 0x20 && v < 0x7f && v != '\'' && v != '\\') return std::string("'") + static_cast<char>(v) + "'";
            char buf[24];
            std::snprintf(buf, sizeof buf, "'\\u{%X}'", static_cast<unsigned>(v));
            return buf;
        }
        return Dec(v);
    }
    // The number a `const` type parameter of the instance being worked on stands for, or null.
    const Type* ConstParamValue(const std::string& name) const {
        if (!bind) return nullptr;
        auto b = bind->find(name);
        return b != bind->end() && b->second->kind == Type::Kind::Value ? b->second : nullptr;
    }
    // The whole-number type a `const` type parameter is declared with (`const unsigned long N`).
    const Type* ConstParamType(const TypeParam& tp, const ModScope& ms) {
        const auto* saved = bind;
        bind = nullptr;
        const Type* t = nullptr;
        try {
            t = Resolve(*tp.constType, ms);
        } catch (...) {
            bind = saved;
            throw;
        }
        bind = saved;
        if (!t->IsInt() && t != boolT && !t->IsChar())
            Fail("OS2056", tp.constType->line, tp.constType->col,
                 "a `const` type parameter is a whole number (signed char, short, int, long or their unsigned forms), "
                 "a bool or a char, not " + A(t->name) + ": `" + tp.name + "` is given a value known while compiling" +
                     (t == strT || t->name == "string" ? " (text is not one: each value makes its own copy of the "
                                                         "generic, so pass the text as an argument)" : ""));
        return t;
    }
    // Every `const` type parameter of a generic has a whole-number type (checked where the generic is declared).
    void CheckConstParams(const std::vector<TypeParam>& tps, const ModScope& ms) {
        for (const TypeParam& tp : tps)
            if (tp.isConst) ConstParamType(tp, ms);
    }
    static bool HasConstParam(const std::vector<TypeParam>& tps) {
        for (const TypeParam& tp : tps)
            if (tp.isConst) return true;
        return false;
    }
    // One type argument of a generic: a type for a type parameter, a number for a `const` one. `ms` is where the
    // argument is written, `tms` the generic's own module (where the parameter's type is read).
    const Type* TypeArg(const TypeParam& tp, const TypeRef& r, const ModScope& ms, const ModScope& tms,
                        const std::string& what) {
        if (!tp.isConst) {
            if (r.kind == TypeRef::Kind::Value)
                Fail("OS2056", r.line, r.col,
                     "`" + tp.name + "` of `" + what + "` is a type parameter: give a type here, not a number");
            return Resolve(r, ms);
        }
        const Type* ct = ConstParamType(tp, tms);
        if (!ct->IsInt()) return ConstArgOf(ct, ScalarTypeArg(tp, ct, r, ms, what));
        const std::string need = "`" + tp.name + "` of `" + what + "` is a `const " + ct->name + "`: give a whole "
                                 "number known while compiling";
        i128 v = 0;
        if (r.kind == TypeRef::Kind::Value) {
            sizeWhat_ = "a `const` type argument";
            struct Back {
                std::string& w;
                ~Back() { w = "an array size"; }
            } back{sizeWhat_};
            v = SizeConst(*r.size, ms);
        } else if (r.kind == TypeRef::Kind::Named && r.args.empty() && r.name.compare(0, 5, "$type") == 0 &&
                   typeRefs_.count(r.name) && typeRefs_.at(r.name)->kind == Type::Kind::Value) {
            v = typeRefs_.at(r.name)->cvalue;  // an argument the checker wrote back (a copy it made)
        } else if (r.kind == TypeRef::Kind::Named && r.args.empty() && NamesConstant(r.name, ms)) {
            Expr name;
            name.kind = ExprKind::Name;
            name.text = r.name;
            name.line = r.line;
            name.col = r.col;
            if (r.name.find('.') != std::string::npos) {  // `lib.SIZE`: a constant of another module
                const std::size_t dot = r.name.rfind('.');
                name.kind = ExprKind::Field;
                name.text = r.name.substr(dot + 1);
                auto base = std::make_unique<Expr>();
                base->kind = ExprKind::Name;
                base->text = r.name.substr(0, dot);
                base->line = r.line;
                base->col = r.col;
                name.kids.push_back(std::move(base));
            }
            v = SizeConst(name, ms);
        } else {
            Fail("OS2056", r.line, r.col, need + ", not " + (r.kind == TypeRef::Kind::Named && r.args.empty() &&
                                                             !LooksLikeTypeName(r.name, ms) ? "`" + r.name + "` (not a constant)"
                                                             : "the type `" + TypeRefShown(r) + "`"));
        }
        if (!Fits(v, ct)) Fail("OS2003", r.line, r.col, Dec(v) + " does not fit in " + ct->name + ", the type of `" + tp.name + "` of `" + what + "`");
        return ConstArgOf(ct, v);
    }
    // design note 123: the value of a `const bool` or `const char` type argument: `true`, `false`, a character, a
    // constant of that type (`DEBUG`, `lib.SEP`), a `const` parameter of the generic being worked on, `!` and `&&` `||`
    // on bools.
    i128 ScalarTypeArg(const TypeParam& tp, const Type* ct, const TypeRef& r, const ModScope& ms, const std::string& what) {
        const std::string need = "`" + tp.name + "` of `" + what + "` is a `const " + ct->name + "`: give " +
                                 (ct == boolT ? "true, false or a bool constant" : "a character ('a') or a char constant");
        if (r.kind == TypeRef::Kind::Value) return ConstScalar(*r.size, ms, ct, need);
        if (r.kind == TypeRef::Kind::Named && r.args.empty() && r.name.compare(0, 5, "$type") == 0 && typeRefs_.count(r.name)) {
            const Type* a = typeRefs_.at(r.name);  // an argument the checker wrote back (a copy it made)
            if (a->kind == Type::Kind::Value && a->elem == ct) return a->cvalue;
        }
        if (r.kind == TypeRef::Kind::Named && r.args.empty() && !LooksLikeTypeName(r.name, ms)) {
            Expr name;
            name.kind = ExprKind::Name;
            name.text = r.name;
            name.line = r.line;
            name.col = r.col;
            if (r.name.find('.') != std::string::npos) {  // `lib.SEP`
                const std::size_t dot = r.name.rfind('.');
                name.kind = ExprKind::Field;
                name.text = r.name.substr(dot + 1);
                auto base = std::make_unique<Expr>();
                base->kind = ExprKind::Name;
                base->text = r.name.substr(0, dot);
                base->line = r.line;
                base->col = r.col;
                name.kids.push_back(std::move(base));
            }
            return ConstScalar(name, ms, ct, need);
        }
        Fail("OS2056", r.line, r.col, need + ", not the type `" + TypeRefShown(r) + "`");
    }
    // A `bool` or `char` known while compiling, of the type `want` (design note 123); `need` starts the message.
    i128 ConstScalar(const Expr& e, const ModScope& ms, const Type* want, const std::string& need) {
        auto typed = [&](const Type* t, i128 v, const std::string& shown) -> i128 {
            if (t != want) FailAt("OS2056", e, need + ", not " + shown + " (" + A(t->name) + ")");
            return v;
        };
        switch (e.kind) {
        case ExprKind::Bool: return typed(boolT, e.boolValue ? 1 : 0, e.boolValue ? "`true`" : "`false`");
        case ExprKind::Char: return typed(charT, e.value, "a character");
        case ExprKind::Name: {
            const int raw = fn ? Lookup(e.text) : -1;
            if (raw <= -2) {
                const ConstInfo& c = localConsts[static_cast<std::size_t>(-2 - raw)];
                return typed(c.type, c.value, "`" + e.text + "`");
            }
            if (raw == -1)
                if (const Type* cv = ConstParamValue(e.text)) return typed(cv->elem, cv->cvalue, "`" + e.text + "`");
            auto it = ms.consts.find(e.text);
            if (raw == -1 && it != ms.consts.end()) {
                EnsureConst(it->second);
                const ConstInfo& c = P.consts[static_cast<std::size_t>(it->second)];
                return typed(c.type, c.value, "`" + e.text + "`");
            }
            FailAt("OS2056", e, need + ", not `" + e.text + "` (not a constant)");
        }
        case ExprKind::Field:
            if (const ConstInfo* q = QualConst(e, true)) return typed(q->type, q->value, "`" + e.text + "`");
            break;
        case ExprKind::Unary:
            if (e.op == "!" && want == boolT) return ConstScalar(*e.kids[0], ms, want, need) ? 0 : 1;
            break;
        case ExprKind::Binary:
            if ((e.op == "&&" || e.op == "||") && want == boolT) {
                const i128 a = ConstScalar(*e.kids[0], ms, want, need), b = ConstScalar(*e.kids[1], ms, want, need);
                return e.op == "&&" ? (a && b) : (a || b);
            }
            break;
        case ExprKind::Int: FailAt("OS2056", e, need + ", not the number " + e.text);
        default: break;
        }
        FailAt("OS2056", e, need);
    }
    // Whether a name given as a type argument is a constant: a local or module `const`, another module's
    // (`lib.SIZE`), or a `const` type parameter of the generic being worked on.
    bool NamesConstant(const std::string& n, const ModScope& ms) {
        if (n.find('.') != std::string::npos) {
            const std::size_t dot = n.rfind('.');
            auto im = ms.imports.find(n.substr(0, dot));
            if (im == ms.imports.end()) return false;
            const ModScope* other = FindScope(im->second);
            return other && other->consts.count(n.substr(dot + 1));
        }
        if (fn && Lookup(n) <= -2) return true;
        return ConstParamValue(n) || ms.consts.count(n);
    }
    // A name written where a number is wanted that reads as a type (a primitive word, a type parameter, or a
    // struct, enum or interface of the module), for the message.
    bool LooksLikeTypeName(const std::string& n, const ModScope& ms) const {
        if (n.find(' ') != std::string::npos || n == "int" || n == "long" || n == "short" || n == "bool" ||
            n == "char" || n == "float" || n == "double" || n == "string_view" || n == "string")
            return true;
        if (bind && bind->count(n)) return true;
        return ms.structs.count(n) || ms.enums.count(n) || ms.ifaces.count(n);
    }
    static std::string TypeRefShown(const TypeRef& r) {
        std::string s = r.name;
        if (!r.args.empty()) s += "<..>";
        if (r.kind == TypeRef::Kind::Ptr) s = "ptr<..>";
        if (r.kind == TypeRef::Kind::Array) s = "..[N]";
        if (r.kind == TypeRef::Kind::Slice) s = "..[]";
        if (r.kind == TypeRef::Kind::Func) s = "(..) => ..";
        return s;
    }
    // The type arguments written after a generic's name, each read for its parameter.
    std::vector<const Type*> TypeArgList(const std::vector<TypeParam>& tps, const std::vector<std::unique_ptr<TypeRef>>& rs,
                                         const ModScope& ms, const ModScope& tms, const std::string& what) {
        std::vector<const Type*> args;
        for (std::size_t i = 0; i < rs.size(); ++i)
            args.push_back(i < tps.size() ? TypeArg(tps[i], *rs[i], ms, tms, what) : Resolve(*rs[i], ms));
        for (std::size_t i = rs.size(); i < tps.size() && tps[i].constDefault; ++i)
            args.push_back(DefaultTypeArg(tps, args, tms, what));  // `Grid<int, 3>` with `const int H = W` (note 123)
        return args;
    }
    // ---- defaults of `const` type parameters (design note 123): `struct Grid<T, const int W, const int H = W>`.
    // A use may leave out the last arguments when their parameters have defaults; `Grid<int, 3>` and `Grid<int, 3, 3>`
    // are then one copy (the instance key holds every argument).
    static bool ArityFits(const std::vector<TypeParam>& tps, std::size_t n) {
        return n <= tps.size() && n >= RequiredTypeArgs(tps);
    }
    static std::size_t RequiredTypeArgs(const std::vector<TypeParam>& tps) {
        std::size_t n = 0;
        while (n < tps.size() && !tps[n].constDefault) ++n;
        return n;
    }
    static std::string ArityText(const std::vector<TypeParam>& tps) {
        const std::size_t least = RequiredTypeArgs(tps);
        if (least == tps.size()) return Plural(tps.size(), "type argument");
        return std::to_string(least) + " to " + std::to_string(tps.size()) + " type arguments";
    }
    // The default of the next parameter after `before`, worked out in the generic's own module (its file for the
    // messages), where the parameters before it read as the arguments given for them.
    const Type* DefaultTypeArg(const std::vector<TypeParam>& tps, const std::vector<const Type*>& before,
                               const ModScope& tms, const std::string& what) {
        const TypeParam& tp = tps[before.size()];
        std::map<std::string, const Type*> b;
        for (std::size_t i = 0; i < before.size(); ++i) b[tps[i].name] = before[i];
        TypeRef r;
        r.kind = TypeRef::Kind::Value;
        r.line = tp.constDefault->line;
        r.col = tp.constDefault->col;
        r.size = CloneExpr(tp.constDefault.get());
        Context saved = SaveContext();
        const Type* out = nullptr;
        try {
            EnterModule(tms.name);
            bind = &b;
            InFile(tms.file, [&] { out = TypeArg(tp, r, tms, tms, what); });
        } catch (...) {
            RestoreContext(saved);
            throw;
        }
        RestoreContext(saved);
        return out;
    }

    const Type* Resolve(const TypeRef& r, const ModScope& ms) {
        if (r.kind == TypeRef::Kind::Func && r.cFunc) {
            std::vector<const Type*> ps;
            for (const auto& a : r.args) {
                const Type* t = Resolve(*a, ms);
                NeedCPointerValue(t, a->line, a->col);
                ps.push_back(t);
            }
            const Type* res = r.elem ? Resolve(*r.elem, ms) : voidT;
            if (res != voidT) NeedCPointerValue(res, r.elem->line, r.elem->col);
            return FuncOf(ps, res, true);
        }
        if (r.kind == TypeRef::Kind::Func) {
            std::vector<const Type*> ps;
            for (const auto& a : r.args) {
                const Type* t = Resolve(*a, ms);
                if (t == voidT) Fail("OS2002", a->line, a->col, "a parameter cannot be void");
                if (ContainsSlice(t)) Fail("OS2011", a->line, a->col, "a slice parameter of a function type is not in the language yet");
                ps.push_back(t);
            }
            const Type* res = r.elem ? Resolve(*r.elem, ms) : voidT;
            if (ContainsSlice(res)) Fail("OS2011", r.elem->line, r.elem->col, "returning a slice is not in the language yet (stage 5: borrows)");
            const Type* err = nullptr;
            if (r.error) {
                err = Resolve(*r.error, ms);
                ErrorType(err, r.error->line, r.error->col);
            }
            return FuncOf(ps, res, false, err);
        }
        if (r.kind == TypeRef::Kind::Array || r.kind == TypeRef::Kind::Slice) {
            const Type* el = Resolve(*r.elem, ms);
            if (ContainsSlice(el))
                Fail("OS2011", r.line, r.col,
                     "a slice inside an array or another slice is not in the language yet (stage 5: borrows)");
            if (el->kind == Type::Kind::Struct) Layout(el->structId);
            if (el->kind == Type::Kind::Enum) LayoutEnum(el->enumId);
            if (r.kind == TypeRef::Kind::Slice) return r.readOnly ? ReadOnlySliceOf(el) : SliceOf(el);
            if (const Type* en = SizeEnum(*r.size, ms)) return EnumArrayOf(el, en);  // `T[E]` (round E3)
            i128 n = SizeConst(*r.size, ms);
            if (n < 1) FailAt("OS2021", *r.size, "an array needs at least 1 element, not " + Dec(n));
            i128 per = el->size > 0 ? el->size : 1;
            if (n > kMaxTypeBytes || n * per > kMaxTypeBytes)
                FailAt("OS2021", *r.size, "an array of " + Dec(n) + " " + el->name + " is too large (the limit is 1 GiB)");
            return ArrayOf(el, static_cast<long long>(n));
        }
        if (r.kind == TypeRef::Kind::Ptr) {
            // `ptr<void>` (design note 116.6): a pointer to memory of no known type. `void` is a type only here.
            if (r.elem->kind == TypeRef::Kind::Named && r.elem->name == "void" && r.elem->args.empty()) return PtrTo(voidT);
            return PtrTo(Resolve(*r.elem, ms));
        }
        std::string n = r.name;
        if (n.size() > 5 && n.compare(0, 5, "$type") == 0) {  // a type the checker named in code it made (round E6)
            auto t = typeRefs_.find(n);
            if (t != typeRefs_.end()) {
                if (t->second->kind == Type::Kind::Value)
                    Fail("OS2002", r.line, r.col, "the number " + t->second->name + " (a `const` type argument) is not a type");
                return t->second;
            }
        }
        if (r.kind == TypeRef::Kind::Value)
            Fail("OS2056", r.line, r.col, "a number is given where a type is wanted (a number is the argument of a `const` "
                                          "type parameter only)");
        if (bind && r.args.empty()) {  // a type parameter of the generic instance being worked on
            auto b = bind->find(n);
            if (b != bind->end()) {
                if (b->second->kind == Type::Kind::Value)
                    Fail("OS2002", r.line, r.col, "`" + n + "` is a number (a `const` type parameter, here " + b->second->name +
                                                      "), not a type");
                return b->second;
            }
        }
        // The primitive types, by their C++-style names (owner, 2026-12-04). Sizes are the same on every target:
        // signed char and unsigned char 1 byte, short 2, int 4, long 8 (also on Windows), float 4, double 8, char 4
        // (one Unicode scalar value), bool 1.
        if (const Type* vt = VecType(n)) return vt;  // the SIMD vector types (design note 61)
        if (n == "signed char") return i8;
        if (n == "short") return i16;
        if (n == "int") return i32;
        if (n == "long") return i64;
        if (n == "unsigned char") return u8;
        if (n == "unsigned short") return u16;
        if (n == "unsigned int") return u32;
        if (n == "unsigned long") return u64;
        if (n == "bool") return boolT;
        if (n == "string_view") return strT;
        if (n == "float") return f32T;
        if (n == "double") return f64T;
        if (n == "char") return charT;
        if (int ai = FindAlias(n, ms, r.line, r.col); ai >= 0) {  // `type Name = ..` (design note 116.3)
            const AliasDecl& ad = *aliasInfos_[static_cast<std::size_t>(ai)].decl;
            if (ad.typeParams.empty() && !r.args.empty()) Fail("OS2056", r.line, r.col, "`" + ad.name + "` takes no type arguments");
            if (!ArityFits(ad.typeParams, r.args.size()))
                Fail("OS2056", r.line, r.col,
                     "`" + ad.name + "` takes " + ArityText(ad.typeParams) + " (" + ad.name + "<" +
                         ParamList(ad.typeParams) + ">), got " + std::to_string(r.args.size()));
            std::vector<const Type*> args =
                TypeArgList(ad.typeParams, r.args, ms, ScopeOf(aliasInfos_[static_cast<std::size_t>(ai)].module), ad.name);
            return AliasOf(ai, args, r.line, r.col);
        }
        RefuseOldTypeName(n, r.line, r.col);
        if (n == "void") Fail("OS2002", r.line, r.col, "`void` is not a type of value");
        {  // an interface (a generic one makes the instance for its type arguments)
            // the module's own struct or enum hides an interface of the prelude of that name (a `struct Text` of the
            // program and okay.core's Text, round E3)
            const bool local = n.find('.') == std::string::npos;
            int ii = local && ms.ifaces.count(n) ? ms.ifaces.at(n)
                     : local && (ms.structs.count(n) || ms.enums.count(n)) ? -1
                                                                           : FindNamed(n, ms, kFindIface, r.line, r.col);
            if (ii >= 0) {
                const IfaceInfo& in = P.ifaces[static_cast<std::size_t>(ii)];
                const std::vector<TypeParam>& tps = in.decl->typeParams;
                if (!in.isGeneric && !r.args.empty()) Fail("OS2056", r.line, r.col, "`" + in.name + "` takes no type arguments");
                if (in.isGeneric && !ArityFits(tps, r.args.size()))
                    Fail("OS2056", r.line, r.col,
                         "`" + in.name + "` takes " + ArityText(tps) + " (" + in.name + "<" +
                             ParamList(tps) + ">), got " + std::to_string(r.args.size()));
                if (!in.isGeneric) return in.type;
                std::vector<const Type*> args = TypeArgList(tps, r.args, ms, ScopeOf(in.module), in.name);
                return InstIface(ii, args, P.files[static_cast<std::size_t>(ms.file)]->path + ":" + std::to_string(r.line) +
                                               ":" + std::to_string(r.col));
            }
        }
        if (n == "$tuple") {  // `(T, U)` (round E6, X18): okay.core's Tuple2<T, U> .. Tuple4
            std::vector<const Type*> args;
            for (const auto& ta : r.args) {
                const Type* a = Resolve(*ta, ms);
                if (a == voidT) Fail("OS2002", ta->line, ta->col, "a tuple's item cannot be void");
                args.push_back(a);
            }
            const ModScope& core = ScopeOf("okay.core");
            auto t = core.structs.find("Tuple" + std::to_string(args.size()));
            if (t == core.structs.end()) Fail("OS2001", r.line, r.col, "okay.core has no tuple of " + std::to_string(args.size()));
            instLine_ = r.line;
            instCol_ = r.col;
            return InstStruct(t->second, args);
        }
        if (n == "$event") return EventOf(r, ms);  // `event Died(int hp)` (design note 73)
        // the module's own names first (an `enum List` of the module hides the library's List), then the prelude's
        int sid = -1, eid = -1;
        if (n.find('.') == std::string::npos && ms.enums.count(n)) {
            eid = ms.enums.at(n);
        } else {
            sid = FindNamed(n, ms, kFindStruct, r.line, r.col);
            eid = sid < 0 ? FindNamed(n, ms, kFindEnum, r.line, r.col) : -1;
        }
        if (sid >= 0 || eid >= 0) {
            bool generic = sid >= 0 ? P.structs[static_cast<std::size_t>(sid)].isGeneric : P.enums[static_cast<std::size_t>(eid)].isGeneric;
            const std::vector<TypeParam>& tps =
                sid >= 0 ? P.structs[static_cast<std::size_t>(sid)].decl->typeParams : P.enums[static_cast<std::size_t>(eid)].decl->typeParams;
            const std::string& shown = sid >= 0 ? P.structs[static_cast<std::size_t>(sid)].name : P.enums[static_cast<std::size_t>(eid)].name;
            if (!generic && !r.args.empty())
                Fail("OS2056", r.line, r.col, "`" + shown + "` takes no type arguments");
            if (generic && !ArityFits(tps, r.args.size()))
                Fail("OS2056", r.line, r.col,
                     "`" + shown + "` takes " + ArityText(tps) + " (" + shown + "<" + ParamList(tps) +
                         ">), got " + std::to_string(r.args.size()));
            if (!generic) {
                // an enum is laid out where its size is needed (a field, an element, a variable), not here: a Box<E>
                // inside E's own cases must be able to name E while E is being laid out
                if (sid >= 0) return P.structs[static_cast<std::size_t>(sid)].type;
                return P.enums[static_cast<std::size_t>(eid)].type;
            }
            std::vector<const Type*> args = TypeArgList(
                tps, r.args, ms,
                ScopeOf(sid >= 0 ? P.structs[static_cast<std::size_t>(sid)].module : P.enums[static_cast<std::size_t>(eid)].module),
                shown);
            instLine_ = r.line;
            instCol_ = r.col;
            return sid >= 0 ? InstStruct(sid, args) : InstEnum(eid, args);
        }
        if (n == "dynamic")  // okay.dynamic is loaded when a file writes the word (Frontend.cpp); not found means it was not
            Fail("OS2001", r.line, r.col, "`dynamic` needs the standard library's okay.dynamic, which this build does not have");
        if (n == "Self")
            Fail("OS2121", r.line, r.col, "`Self` is the type a method belongs to: it can be written in an interface and in "
                                          "the methods of a struct or class, not here");
        if (n == "String")  // okay.text's text type is `string` now; a program's own String was found above
            Fail("OS2100", r.line, r.col, "`String` is not a type in OkayScript any more: write `string`");
        if (IsOldLibraryName(r.name))  // `std.collections.List<long>`: the module is okay.collections now
            Fail("OS2102", r.line, r.col, OldLibraryMessage(r.name.substr(0, r.name.rfind('.'))));
        FailMeant("OS2001", r.line, r.col, "unknown type `" + r.name + "`", r.name, TypeNamesIn(ms));
    }

    // "a " or "an " and the type's name, as messages say it: an int, an unsigned char, a string_view, an Item.
    static std::string A(const std::string& name) {
        const char c = name.empty() ? 'x' : static_cast<char>(std::tolower(static_cast<unsigned char>(name[0])));
        const bool vowel = c == 'a' || c == 'e' || c == 'i' || c == 'o' || name.compare(0, 8, "unsigned") == 0;
        return (vowel ? "an " : "a ") + name;
    }
    // A type name OkayScript no longer has (owner, 2026-12-04: the C++-style names): OS2100, naming what to write.
    // `string` is refused only where no type of that name is found (a program may have its own struct String), at the
    // end of Resolve.
    static std::string NewTypeName(const std::string& n) {   // the one table, shared with the script VM
        const char* now = okayscript::RemovedTypeWord(n);
        return now ? std::string(now) : std::string();
    }
    static void RefuseOldTypeName(const std::string& n, int line, int col) {
        if (n != "String") {
            std::string now = NewTypeName(n);
            if (!now.empty())
                Fail("OS2100", line, col, okayscript::RemovedTypeMessage(n));
        }
        if (n == "signed")
            Fail("OS2100", line, col,
                 "`signed` alone is not a type in OkayScript: write `signed char` (8 bits), or `short`, `int` or `long` "
                 "(they are signed)");
        if (n == "unsigned")
            Fail("OS2100", line, col,
                 "`unsigned` alone is not a type in OkayScript: write `unsigned int` (or `unsigned char`, "
                 "`unsigned short`, `unsigned long`)");
        if (n.find(' ') == std::string::npos) return;
        // a run of C type words that is not one of OkayScript's names (ModuleParser's MergeTypeWords)
        std::string write;
        if (n == "long long" || n == "long int" || n == "signed long" || n == "signed long long" || n == "signed long int")
            write = "write `long` (64 bits on every target)";
        else if (n == "unsigned long long" || n == "unsigned long int")
            write = "write `unsigned long` (64 bits on every target)";
        else if (n == "short int" || n == "signed short" || n == "signed short int")
            write = "write `short`";
        else if (n == "unsigned short int")
            write = "write `unsigned short`";
        else if (n == "signed int")
            write = "write `int`";
        else if (n == "long double")
            write = "write `double` (64-bit IEEE 754, the widest floating point type)";
        else if (n.compare(0, 9, "unsigned ") == 0 && (n.find("float") != std::string::npos || n.find("double") != std::string::npos))
            write = "there is no unsigned floating point type: write `float` or `double`";
        else
            write = "OkayScript's names are signed char, short, int, long, unsigned char, unsigned short, unsigned int, "
                    "unsigned long, float, double, char and bool";
        Fail("OS2100", line, col, "`" + n + "` is not a type in OkayScript: " + write);
    }

    static std::string ParamList(const std::vector<TypeParam>& tps) {
        std::string out;
        for (std::size_t i = 0; i < tps.size(); ++i) out += (i ? ", " : "") + tps[i].name;
        return out;
    }
    static std::string ArgNames(const std::vector<const Type*>& args) {
        std::string out;
        for (std::size_t i = 0; i < args.size(); ++i) out += (i ? ", " : "") + args[i]->name;
        return out;
    }
    static std::map<std::string, const Type*> Bindings(const std::vector<TypeParam>& tps, const std::vector<const Type*>& args) {
        std::map<std::string, const Type*> b;
        for (std::size_t i = 0; i < tps.size(); ++i) b[tps[i].name] = args[i];
        return b;
    }

    // ---- interfaces (design note 2.3, section 29)
    // The methods an interface lists: each one's parameters and result, as a FuncInfo that calls are checked against.
    void IfaceMethods(IfaceInfo& ii) {
        if (ii.state == 2) return;
        if (ii.state == 3) Poisoned();  // it failed before (design note 117)
        const ModScope& ms = ScopeOf(ii.module);
        const auto* savedBind = bind;
        std::map<std::string, const Type*> withSelf = ii.tbind;  // an instance of a generic interface reads T as its argument
        withSelf["Self"] = SelfPlaceholder();                     // and Self as the type that implements it (round E2)
        bind = &withSelf;
        struct Restore {
            const std::map<std::string, const Type*>*& b;
            const std::map<std::string, const Type*>* v;
            ~Restore() { b = v; }
        } restore{bind, savedBind};
        if (ii.state == 1) Fail("OS2004", ii.decl->line, ii.decl->col, ii.name + " extends itself (through the interfaces it extends)");
        ii.state = 1;
        std::set<std::string> names;
        if (ii.decl->base) {  // `interface Solid : Shape`: Shape's methods first, so a Solid vtable starts as a Shape one
            const TypeRef& br = *ii.decl->base;
            const Type* bt = Resolve(br, ms);
            if (bt->kind != Type::Kind::Iface) Fail("OS2062", br.line, br.col, "`" + bt->name + "` is not an interface");
            IfaceInfo& bi = P.ifaces[static_cast<std::size_t>(bt->ifaceId)];
            InFile(ScopeOf(bi.module).file, [&] { IfaceMethods(bi); });
            ii.base = bt->ifaceId;
            for (std::size_t k = 0; k < bi.methods.size(); ++k) {
                FuncInfo g = bi.methods[k];
                g.params[0] = ii.type;
                names.insert(g.name);
                ii.methods.push_back(std::move(g));
                ii.owner.push_back(bi.owner[k]);
            }
        }
        for (const auto& mr : ii.decl->moreBases) {  // round E6 (X11): the methods of B and later bases, after A's
            const Type* bt = Resolve(*mr, ms);
            if (bt->kind != Type::Kind::Iface) Fail("OS2062", mr->line, mr->col, "`" + bt->name + "` is not an interface");
            IfaceInfo& bi = P.ifaces[static_cast<std::size_t>(bt->ifaceId)];
            InFile(ScopeOf(bi.module).file, [&] { IfaceMethods(bi); });
            if (bt->ifaceId == ii.base || std::find(ii.moreBases.begin(), ii.moreBases.end(), bt->ifaceId) != ii.moreBases.end())
                Fail("OS2004", mr->line, mr->col, ii.name + " already extends " + bi.name);
            ii.moreBases.push_back(bt->ifaceId);
            for (std::size_t k = 0; k < bi.methods.size(); ++k) {
                FuncInfo g = bi.methods[k];
                if (!names.insert(g.name).second) {
                    // the same method reached twice (a base both share) is one method; two different ones are refused
                    bool same = false;
                    for (const FuncInfo& h : ii.methods)
                        if (h.name == g.name && h.params.size() == g.params.size() && h.result == g.result &&
                            std::equal(h.params.begin() + 1, h.params.end(), g.params.begin() + 1))
                            same = true;
                    if (!same)
                        Fail("OS2004", mr->line, mr->col, ii.name + " gets two methods `" + g.name + "` of different shapes "
                                                              "from its bases");
                    continue;
                }
                g.params[0] = ii.type;
                ii.methods.push_back(std::move(g));
                ii.owner.push_back(bi.owner[k]);
            }
        }
        const int self = ii.type->ifaceId;
        for (const FuncDecl& md : ii.decl->methods) {
            if (!names.insert(md.name).second)
                Fail("OS2004", md.line, md.col,
                     "method `" + md.name + "` is already in " + ii.name +
                         (ii.base >= 0 ? " (from " + P.ifaces[static_cast<std::size_t>(ii.base)].name + ")" : std::string()));
            if (md.thisMode == ParamMode::Own)
                Fail("OS2063", md.line, md.col, "an interface method takes `this` or `ref this` (the interface value keeps its struct)");
            FuncInfo g;
            g.name = md.name;
            g.module = ii.module;
            g.display = ii.name + "." + md.name;
            g.decl = &md;
            g.params.push_back(ii.type);
            g.modes.push_back(md.thisMode);
            g.result = md.result ? Resolve(*md.result, ms) : voidT;
            if (md.errorType) {  // a throwing interface method (design note 49): the error word comes back through the vtable call
                g.error = Resolve(*md.errorType, ms);
                ErrorType(g.error, md.errorType->line, md.errorType->col);
            }
            for (const Param& p : md.params) {
                if (p.def) FailAt("OS2066", *p.def, "an interface method's parameters have no default values");
                g.params.push_back(Resolve(*p.type, ms));
                g.modes.push_back(p.mode);
            }
            g.refResult = md.refResult;
            ii.methods.push_back(std::move(g));
            ii.owner.push_back(self);
        }
        // a `ref` result (round E3: math.Fieldwise's Get and At) only where no interface value is ever made: in an
        // interface whose methods take or give Self (a constraint, OS2122), so every call goes to the struct's own method
        bool usesSelf = false;
        for (const FuncInfo& g : ii.methods) {
            usesSelf = usesSelf || g.result == selfT_;
            for (const Type* pt : g.params) usesSelf = usesSelf || pt == selfT_;
        }
        for (std::size_t k = 0; k < ii.methods.size(); ++k)
            if (ii.methods[k].refResult && !usesSelf)
                Fail("OS2063", ii.methods[k].decl->line, ii.methods[k].decl->col,
                     "an interface method returns a `ref` place only in an interface whose methods take or give Self (one "
                     "that is never the type of a value)");
        ii.state = 2;
    }
    // Whether interface a is b or extends it through first bases (a value of a is then a value of b: the vtable of a
    // starts with b's methods).
    bool IfaceIs(int a, int b) const {
        for (int i = a; i >= 0; i = P.ifaces[static_cast<std::size_t>(i)].base)
            if (i == b) return true;
        return false;
    }
    // Whether interface a is b or extends it through any of its bases (round E6, X11: `interface C : A, B`).
    bool IfaceExtends(int a, int b) const {
        if (a == b) return true;
        const IfaceInfo& ii = P.ifaces[static_cast<std::size_t>(a)];
        if (ii.base >= 0 && IfaceExtends(ii.base, b)) return true;
        for (int m : ii.moreBases)
            if (IfaceExtends(m, b)) return true;
        return false;
    }
    // Every interface a extends, a itself first.
    void IfaceAll(int a, std::vector<int>& out) const {
        if (std::find(out.begin(), out.end(), a) != out.end()) return;
        out.push_back(a);
        const IfaceInfo& ii = P.ifaces[static_cast<std::size_t>(a)];
        if (ii.base >= 0) IfaceAll(ii.base, out);
        for (int m : ii.moreBases) IfaceAll(m, out);
    }
    // The constraints the built-in types meet (round E2, design note 66), declared in the library as interfaces and
    // known here by name: core.Ordered (< <= > >= and Compare: every number, char, string_view, and a struct with
    // Compare), math.Number (Ordered, and + - * /: every integer type, float and double), math.Integer (Number, and
    // % & | ^ << >> +% -% *%: the integer types) and math.Floating (Number, and float literals: float and double).
    enum { kOrdered = 1, kNumber = 2, kInteger = 3, kFloating = 4 };
    int BuiltinIface(int id) const {
        const IfaceInfo& ii = P.ifaces[static_cast<std::size_t>(id)];
        if (ii.module == "okay.core" && ii.name == "Ordered") return kOrdered;
        if (ii.module != "okay.math") return 0;
        return ii.name == "Number" ? kNumber : ii.name == "Integer" ? kInteger : ii.name == "Floating" ? kFloating : 0;
    }
    static bool BuiltinMeets(const Type* t, int k) {
        switch (k) {
        case kOrdered: return t->IsInt() || t->IsFloat() || t->IsChar() || t->kind == Type::Kind::Str;
        case kNumber: return t->IsInt() || t->IsFloat();
        case kInteger: return t->IsInt();
        case kFloating: return t->IsFloat();
        }
        return false;
    }
    static const char* BuiltinName(int k) {
        return k == kOrdered ? "Ordered" : k == kNumber ? "math.Number" : k == kInteger ? "math.Integer" : "math.Floating";
    }
    // A type parameter (a body checked against its constraints) that one of its constraints makes k (Integer is a
    // Number, a Number is Ordered: the interfaces extend each other in the library).
    bool ParamMeets(const Type* t, int k) const {
        if (!t || t->kind != Type::Kind::Param) return false;
        for (int b : t->bounds) {
            std::vector<int> all;
            IfaceAll(b, all);
            for (int i : all)
                if (BuiltinIface(i) == k || (k == kNumber && (BuiltinIface(i) == kInteger || BuiltinIface(i) == kFloating)) ||
                    (k == kOrdered && BuiltinIface(i) >= kNumber))
                    return true;
        }
        return false;
    }
    // What `op` on the type parameter t needs (OS2124 when its constraints do not give it).
    void NeedParam(const Type* t, int k, const std::string& what, int line, int col) {
        if (ParamMeets(t, k)) return;
        Fail("OS2124", line, col, what + " on `" + t->name + "` needs `" + t->name + ": " + BuiltinName(k) +
                                      "` (a type parameter has only what its constraints give)");
    }
    // `Self` in an interface's methods: the type that implements it. One placeholder type stands for it in the
    // interface's own method list; a struct's method matches it with its own type, a call on a type parameter with
    // that parameter. An interface whose methods take or give Self is a constraint only (OS2122): an interface value
    // would not know which type its argument must be.
    const Type* SelfPlaceholder() {
        if (!selfT_) {
            auto t = std::make_unique<Type>();
            t->kind = Type::Kind::Param;
            t->name = "Self";
            t->size = 8;
            t->align = 8;
            selfT_ = t.get();
            P.typeStore.push_back(std::move(t));
        }
        return selfT_;
    }
    bool UsesSelf(int iface) const {
        if (!selfT_) return false;
        for (const FuncInfo& m : P.ifaces[static_cast<std::size_t>(iface)].methods) {
            if (m.result == selfT_) return true;
            for (std::size_t k = 1; k < m.params.size(); ++k)
                if (m.params[k] == selfT_) return true;
        }
        return false;
    }
    void NotAsValue(const Type* it, int line, int col) {
        if (it->kind == Type::Kind::Iface && UsesSelf(it->ifaceId))
            Fail("OS2122", line, col, it->name + " is a constraint only (its methods take or give `Self`, the type that "
                                      "implements it): write a generic, `function F<T: " + it->name + ">(T x)`");
    }
    // `struct S : I, J`: S has each method of I and J, with the same `this`, parameters and result.
    // `extend S : I { methods }` (design note 2.3): S gets the methods (checked in this module) and, in Implements,
    // the interfaces.
    void DeclareExtends(const ModScope& ms, const ModuleFile& file) {
        for (const ExtendDecl& ed : file.extends) {
            if (ed.target->kind == TypeRef::Kind::Named && !ed.target->args.empty()) {  // `extend List<T>` (round E6, X11)
                GenericExtend(ms, ed);
                continue;
            }
            if (ed.target->kind != TypeRef::Kind::Named)
                Fail("OS2062", ed.line, ed.col, "only a struct or a class can be extended");
            const Type* t = Resolve(*ed.target, ms);
            if (t->kind != Type::Kind::Struct)
                Fail("OS2062", ed.line, ed.col, "only a struct or a class can be extended, not `" + t->name + "`");
            StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
            if (si.isGeneric || si.templ >= 0)
                Fail("OS2160", ed.line, ed.col, "a generic type is extended for every type argument: `extend " +
                                                    (si.templ >= 0 ? P.structs[static_cast<std::size_t>(si.templ)].name : si.name) +
                                                    "<T> { .. }`");
            const int sid = t->structId;
            for (const FuncDecl& md : ed.methods) {
                if (md.name == "Init" || md.name == "Cleanup")
                    Fail("OS2046", md.line, md.col, "the " + MemberWord(md.name) + " belongs in the declaration of " + si.name +
                                                        ", not in `extend`");
                DeclareMethod(sid, md, ms);
            }
            for (const auto& r : ed.implements) P.structs[static_cast<std::size_t>(sid)].extendImplements.push_back({r, ms.name});
        }
    }
    // `extend List<T> { methods }` (round E6, X11): every instance of the generic type, those made already and those
    // made later, gets the methods, read with T as its type argument and checked in the module that wrote the extend
    // (only when a call uses them, as an instance's own methods are).
    struct GenericExt {
        int templ = -1;
        const ExtendDecl* decl = nullptr;
        std::string module;
        std::vector<std::string> names;
    };
    std::vector<GenericExt> genericExts_;
    void GenericExtend(const ModScope& ms, const ExtendDecl& ed) {
        const TypeRef& r = *ed.target;
        const int sid = FindNamed(r.name, ms, kFindStruct, r.line, r.col);
        if (sid < 0) Fail("OS2062", ed.line, ed.col, "only a struct or a class can be extended, not `" + r.name + "`");
        const StructInfo& tp = P.structs[static_cast<std::size_t>(sid)];
        if (!tp.isGeneric) Fail("OS2056", r.line, r.col, "`" + tp.name + "` takes no type arguments");
        if (r.args.size() != tp.decl->typeParams.size())
            Fail("OS2056", r.line, r.col, "`" + tp.name + "` takes " + Plural(tp.decl->typeParams.size(), "type argument") +
                                              ", got " + std::to_string(r.args.size()));
        GenericExt ge;
        ge.templ = sid;
        ge.decl = &ed;
        ge.module = ms.name;
        for (const auto& a : r.args) {
            if (a->kind != TypeRef::Kind::Named || !a->args.empty() ||
                std::find(ge.names.begin(), ge.names.end(), a->name) != ge.names.end())
                Fail("OS2160", a->line, a->col, "`extend " + tp.name + "<..>` names a type parameter for each of " + tp.name +
                                                    "'s (`extend " + tp.name + "<" + ParamList(tp.decl->typeParams) +
                                                    ">`): one copy of the methods serves every instance");
            if (IsTypeWord(a->name, ms))
                Fail("OS2160", a->line, a->col, "`extend " + tp.name + "<" + a->name + ">`: an extend names type parameters "
                                                    "(`extend " + tp.name + "<" + ParamList(tp.decl->typeParams) + ">`), and its "
                                                    "methods serve every instance; `" + a->name + "` is a type");
            ge.names.push_back(a->name);
        }
        for (const FuncDecl& md : ed.methods)
            if (md.name == "Init" || md.name == "Cleanup")
                Fail("OS2046", md.line, md.col, "the " + MemberWord(md.name) + " belongs in the declaration of " + tp.name +
                                                    ", not in `extend`");
        genericExts_.push_back(ge);
        for (std::size_t i = 0; i < P.structs.size(); ++i)
            if (P.structs[i].templ == sid) ApplyGenericExt(static_cast<int>(i), genericExts_.back());
    }
    // Whether `n` names a type where it is written (a built-in type, or a struct, enum or interface in sight).
    bool IsTypeWord(const std::string& n, const ModScope& ms) {
        static const char* const words[] = {"int", "long", "short", "char", "bool", "float", "double", "string_view",
                                            "signed char", "unsigned char", "unsigned short", "unsigned int", "unsigned long"};
        for (const char* w : words)
            if (n == w) return true;
        if (VecType(n)) return true;
        return ms.structs.count(n) || ms.enums.count(n) || ms.ifaces.count(n) ||
               FindNamed(n, ms, kFindStruct, 0, 0) >= 0 || FindNamed(n, ms, kFindEnum, 0, 0) >= 0;
    }
    void ApplyGenericExt(int id, const GenericExt& ge) {
        StructInfo& si = P.structs[static_cast<std::size_t>(id)];
        std::map<std::string, const Type*> b;
        for (std::size_t k = 0; k < ge.names.size() && k < si.targs.size(); ++k) b[ge.names[k]] = si.targs[k];
        const ModScope& ms = ScopeOf(ge.module);
        for (const FuncDecl& md : ge.decl->methods) {
            P.structs[static_cast<std::size_t>(id)].defaultDecls.push_back(std::make_shared<FuncDecl>(CloneFunc(md)));
            InFile(ms.file, [&] { DeclareMethod(id, *P.structs[static_cast<std::size_t>(id)].defaultDecls.back(), ms, &b); });
        }
        for (const auto& r : ge.decl->implements) P.structs[static_cast<std::size_t>(id)].extendImplements.push_back({r, ms.name});
    }
    // A generic struct's instances each implement the interfaces (the template itself is never laid out); the
    // interface names are read with the instance's type arguments.
    void Implements(int sid) {
        StructInfo& si = P.structs[static_cast<std::size_t>(sid)];
        if ((si.decl->implements.empty() && si.extendImplements.empty()) || si.isGeneric || si.implementsDone) return;
        si.implementsDone = true;
        const auto* savedBind = bind;
        bind = si.tbind.empty() ? nullptr : &si.tbind;
        struct Restore {
            const std::map<std::string, const Type*>*& b;
            const std::map<std::string, const Type*>* v;
            ~Restore() { b = v; }
        } restore{bind, savedBind};
        std::vector<std::pair<std::shared_ptr<TypeRef>, std::string>> all;
        for (const auto& r : si.decl->implements) all.push_back({r, si.module});
        for (const auto& e : si.extendImplements) all.push_back(e);
        for (const auto& [r, inModule] : all) InFile(ScopeOf(inModule).file, [&, r = r, inModule = inModule] {
            const ModScope& ms = ScopeOf(inModule);
            const Type* it = Resolve(*r, ms);
            if (it->kind != Type::Kind::Iface) Fail("OS2062", r->line, r->col, "`" + it->name + "` is not an interface");
            const IfaceInfo& ii = P.ifaces[static_cast<std::size_t>(it->ifaceId)];
            if (ii.templ >= 0 && P.ifaces[static_cast<std::size_t>(ii.templ)].module == "okay.math" &&
                P.ifaces[static_cast<std::size_t>(ii.templ)].name == "Fieldwise")
                FieldwiseFields(si, ii.tbind.at("T"), *r);  // round E3: every field one number type
            if (int bk = BuiltinIface(it->ifaceId); bk >= kNumber)
                Fail("OS2125", r->line, r->col, std::string("only the built-in number types are ") + BuiltinName(bk) +
                                                    ": " + si.name + " cannot list it (a struct can be Ordered, with a "
                                                    "method `function Compare(this, " + si.name + " other) -> int`)");
            for (std::size_t k = 0; k < ii.methods.size(); ++k) {
                const FuncInfo& want = ii.methods[k];
                auto m = si.methods.find(want.name);
                if (m == si.methods.end()) {
                    const FuncDecl& dd = *want.decl;
                    const IfaceInfo& oi = P.ifaces[static_cast<std::size_t>(ii.owner[k])];
                    if (!dd.body)
                        Fail("OS2063", r->line, r->col, si.name + " does not have `" + want.name + "`, which " + ii.name + " needs");
                    // The interface's default body (design note 2.3): S gets its own copy, checked and compiled as a
                    // method of S that sees only the interface's methods, so it means the same for every struct.
                    for (const FieldDecl& fd : si.decl->fields)
                        if (fd.name == want.name)
                            Fail("OS2063", r->line, r->col, si.name + " has a field `" + want.name + "`, so it cannot take " +
                                                                ii.name + "'s default `" + want.name + "`");
                    si.defaultDecls.push_back(std::make_shared<FuncDecl>(CloneFunc(dd)));
                    si.defaultDecls.back()->vis = Visibility::Public;  // an interface's method: anyone may call it
                    si.defaultDecls.back()->isPublic = true;
                    int idx = -1;
                    InFile(ScopeOf(oi.module).file, [&] {
                        idx = DeclareMethod(sid, *si.defaultDecls.back(), ScopeOf(oi.module), oi.tbind.empty() ? nullptr : &oi.tbind);
                    });
                    P.funcs[static_cast<std::size_t>(idx)].defaultOf = ii.owner[k];
                    m = si.methods.find(want.name);
                }
                const FuncInfo& have = P.funcs[static_cast<std::size_t>(m->second)];
                if (have.decl->vis != Visibility::Public) {  // design note 75: anyone holding the interface may call it
                    const int dl = have.decl->declLine ? have.decl->declLine : have.decl->line;
                    const int dc = have.decl->declLine ? have.decl->declCol : have.decl->col;
                    const std::string at = P.files[static_cast<std::size_t>(have.file)]->path + ":" + std::to_string(dl) + ":" +
                                           std::to_string(dc);
                    if (std::vector<std::string>* list = VisibilityListOut())
                        list->push_back(at + ": public");
                    else
                        Fail("OS2192", dl, dc, "`" + have.display + "` is " + ii.name + "'s `" + want.name + "`, which anyone holding " +
                                                   A(ii.name) + " may call: write `public` before it (add `public` before its "
                                                   "declaration, " + at + ")");
                }
                if (have.error != want.error)  // the caller reads the error word as the interface says
                    Fail("OS2095", have.decl->line, have.decl->col,
                         "`" + have.display + "` " + (have.error ? "throws " + have.error->name : std::string("does not throw")) +
                             ", but " + ii.name + "." + want.name + " " +
                             (want.error ? "throws " + want.error->name : std::string("does not throw")) +
                             ": they must say the same");
                auto self = [&](const Type* t) { return t == selfT_ && selfT_ ? si.type : t; };  // Self is this struct
                bool same = have.result == self(want.result) && have.refResult == want.refResult && have.params.size() == want.params.size() &&
                            !have.isUnsafe;
                for (std::size_t k = 0; same && k < want.params.size(); ++k)
                    same = (have.modes[k] == want.modes[k] || (k == 0 && si.isClass)) &&
                           (k == 0 || have.params[k] == self(want.params[k]));
                if (!same)
                    Fail("OS2063", have.decl->line, have.decl->col,
                         "`" + have.display + "` does not match " + ii.name + "." + want.name + ": it must be written " +
                             Shape(want, si.name));
            }
            for (int done : si.implements)
                if (done == it->ifaceId) Fail("OS2004", r->line, r->col, si.name + " already implements " + ii.name);
            si.implements.push_back(it->ifaceId);
        });
        // implementing Solid (which extends Shape) is implementing Shape too: Shape's methods are among Solid's
        for (std::size_t i = 0, n = si.implements.size(); i < n; ++i) {
            std::vector<int> all;  // round E6: every base, also the second and later ones
            IfaceAll(si.implements[i], all);
            for (int b : all)
                if (std::find(si.implements.begin(), si.implements.end(), b) == si.implements.end()) si.implements.push_back(b);
        }
        if (!ifaceThreadUse_.empty()) ImplementsThreadUse(sid);
    }
    static std::string ModeWord(ParamMode m) { return m == ParamMode::Ref ? "ref " : m == ParamMode::Own ? "own " : ""; }
    static std::string Shape(const FuncInfo& want, const std::string& self) {
        auto shown = [&](const Type* t) { return t->kind == Type::Kind::Param && t->name == "Self" ? self : t->name; };
        std::string out = "`function " + want.name + "(" + ModeWord(want.modes[0]) + "this";
        for (std::size_t k = 1; k < want.params.size(); ++k) out += ", " + ModeWord(want.modes[k]) + shown(want.params[k]);
        out += ")";
        if (want.result && want.result->kind != Type::Kind::Void) out += " -> " + shown(want.result);
        return out + "`";
    }
    // Whether a value of type t can be seen as interface `iface`: a struct that implements it, or a type parameter
    // constrained by it.
    bool HasIface(const Type* t, int iface) const {
        if (int k = BuiltinIface(iface))  // math.Number, math.Integer, math.Floating, core.Ordered (round E2)
            if (BuiltinMeets(t, k)) return true;
        if (t->kind == Type::Kind::Struct) {
            for (int i : P.structs[static_cast<std::size_t>(t->structId)].implements)
                if (i == iface) return true;
        }
        if (t->kind == Type::Kind::Param)
            for (int i : t->bounds)
                if (IfaceExtends(i, iface)) return true;
        return false;
    }
    // A type parameter as a generic body is checked against its constraints.
    // The type parameters of a generic as types of their own, each with its constraints' interfaces. A constraint may
    // name the other parameters (`M: Keyed<K, V>`), so all are made first and the constraints read with them bound.
    std::vector<const Type*> ParamTypes(const std::vector<TypeParam>& tps, const ModScope& ms) {
        std::vector<Type*> made;
        std::map<std::string, const Type*> b;
        for (const TypeParam& tp : tps) {
            auto t = std::make_unique<Type>();
            t->kind = Type::Kind::Param;
            t->name = tp.name;
            t->size = 8;
            t->align = 8;
            made.push_back(t.get());
            b[tp.name] = t.get();
            P.typeStore.push_back(std::move(t));
        }
        const auto* savedBind = bind;
        bind = &b;
        struct Restore {
            const std::map<std::string, const Type*>*& r;
            const std::map<std::string, const Type*>* v;
            ~Restore() { r = v; }
        } restore{bind, savedBind};
        std::vector<const Type*> out(made.begin(), made.end());
        // the constraints without type arguments first (`T: Ordered`), so that one with them (`R: Ranked<T>`, whose
        // interface may itself need T to be Ordered, design note 122) sees what the others can do
        for (std::size_t i = 0; i < tps.size(); ++i)
            for (const auto& c : tps[i].constraints)
                if (c->kind != TypeRef::Kind::Func && c->args.empty()) made[i]->bounds.push_back(Constraint(*c, ms)->ifaceId);
        for (std::size_t i = 0; i < tps.size(); ++i) {
            for (const auto& c : tps[i].constraints) {
                if (c->kind == TypeRef::Kind::Func) {  // round E6: `F: (T) => bool` is checked as that function type
                    out[i] = Resolve(*c, ms);
                    continue;
                }
                if (c->args.empty()) continue;  // done above
                made[i]->bounds.push_back(Constraint(*c, ms)->ifaceId);
            }
            // round E2: a value of a built-in constraint (Ordered, math.Number ...) is read as copied with nothing to
            // clean up; an instance whose type does own something (string) is checked as itself (InstFunc)
            if (ParamMeets(made[i], kOrdered)) made[i]->cleanup = 0;
        }
        return out;
    }
    // Round E6 (X12): the function type a type parameter is constrained to (`F: (T) => bool`), when `pr` names one.
    static const TypeRef* FuncConstraint(const TypeRef& pr, const std::vector<TypeParam>& tps) {
        if (pr.kind != TypeRef::Kind::Named || !pr.args.empty()) return nullptr;
        for (const TypeParam& tp : tps)
            if (tp.name == pr.name)
                for (const auto& c : tp.constraints)
                    if (c->kind == TypeRef::Kind::Func) return c.get();
        return nullptr;
    }
    const Type* Constraint(const TypeRef& r, const ModScope& ms) {
        const Type* it = Resolve(r, ms);
        if (it->kind != Type::Kind::Iface)
            Fail("OS2062", r.line, r.col, "a constraint is an interface, and `" + it->name + "` is not one");
        return it;
    }
    // The type arguments of a generic meet its constraints: each implements the interfaces its parameter lists.
    // A constraint met before the Implements pass (a signature naming `Box<S>` where Box needs `T: I`) is checked
    // right after that pass, when what each struct implements is known; checked earlier, every struct would look as
    // if it implemented nothing.
    struct DeferredNeed {
        const std::vector<TypeParam>* tps;
        std::vector<const Type*> args;
        std::string module, what, at;
        std::map<std::string, const Type*> outer;
        bool hasOuter;
    };
    std::vector<DeferredNeed> deferredNeeds_;
    void NeedConstraints(const std::vector<TypeParam>& tps, const std::vector<const Type*>& args, const std::string& module,
                         const std::string& what, const std::string& at,
                         const std::map<std::string, const Type*>* outer = nullptr) {
        if (!signaturesDone) {
            DeferredNeed d{&tps, args, module, what, at, {}, outer != nullptr};
            if (outer) d.outer = *outer;
            deferredNeeds_.push_back(std::move(d));
            return;
        }
        std::map<std::string, const Type*> b = Bindings(tps, args);  // a constraint may name the other parameters
        if (outer) b.insert(outer->begin(), outer->end());  // round E6: and a method's struct's (`F: (T) => bool`)
        const auto* savedBind = bind;
        struct Restore {
            const std::map<std::string, const Type*>*& r;
            const std::map<std::string, const Type*>* v;
            ~Restore() { r = v; }
        } restore{bind, savedBind};
        for (std::size_t i = 0; i < tps.size() && i < args.size(); ++i)
            for (const auto& c : tps[i].constraints) {
                const Type* it = nullptr;
                bind = &b;
                if (c->kind == TypeRef::Kind::Func) {  // round E6: a function of this shape (a lambda's own type fits)
                    InFile(ScopeOf(module).file, [&] { it = Resolve(*c, ScopeOf(module)); });
                    bind = savedBind;
                    if (args[i] != it && args[i]->plainFn != it) {
                        std::string msg = "`" + tps[i].name + "` of " + what + " is a function " + it->name + ", found " +
                                          args[i]->name + (at.empty() ? "" : " (used at " + at + ")");
                        InFile(ScopeOf(module).file, [&] { Fail("OS2062", c->line, c->col, msg); });
                    }
                    continue;
                }
                InFile(ScopeOf(module).file, [&] { it = Constraint(*c, ScopeOf(module)); });
                bind = savedBind;
                if (!HasIface(args[i], it->ifaceId)) {
                    const int bk = BuiltinIface(it->ifaceId);  // round E2: say which types meet a built-in constraint
                    const char* which = bk == kOrdered ? " (numbers, char and text, and structs with Compare)"
                                        : bk == kNumber ? " (the integer types, float and double)"
                                        : bk == kInteger ? " (signed char ... unsigned long)"
                                        : bk == kFloating ? " (float and double)" : "";
                    std::string msg = args[i]->name + " does not implement " + (bk ? BuiltinName(bk) : it->name) + which +
                                      ", which " + what + " needs of `" + tps[i].name + "`" +
                                      (at.empty() ? "" : " (used at " + at + ")");
                    InFile(ScopeOf(module).file, [&] { Fail("OS2062", c->line, c->col, msg); });  // where the constraint is
                }
            }
    }
    // Where a struct value becomes an interface value: its vtable is made, and its methods are compiled.
    void UseVtable(const Type* st, const Type* it) {
        if (st->kind != Type::Kind::Struct) return;  // a type parameter (a body that is only checked)
        if (!P.vtables.insert({st->structId, it->ifaceId}).second) return;
        StructInfo& si = P.structs[static_cast<std::size_t>(st->structId)];
        for (const FuncInfo& m : P.ifaces[static_cast<std::size_t>(it->ifaceId)].methods)
            P.funcs[static_cast<std::size_t>(si.methods.at(m.name))].used = true;
        if (si.boxDrop >= 0) return;
        const ModScope& mem = ScopeOf("okay.mem");
        P.memAlloc = mem.funcs.at("Alloc");
        P.memFree = mem.funcs.at("Free");
        FuncInfo d;
        d.name = si.name + " box cleanup";
        d.module = si.module;
        d.file = ScopeOf(si.module).file;
        d.decl = si.decl->methods.empty() ? nullptr : &si.decl->methods.front();
        d.display = d.name;
        d.symbol = UniqueSymbol(si.module + "." + si.name + ".$box");
        d.result = voidT;
        d.boxDropOf = st->structId;
        d.checked = true;
        si.boxDrop = static_cast<int>(P.funcs.size());
        P.funcs.push_back(std::move(d));
    }

    // ---- generics (design note 2.2): one instance per template and list of type arguments, made on first use
    std::map<std::pair<int, std::vector<const Type*>>, int> structInst, enumInst, funcInst;
    std::map<int, int> instNest_;  // a generic struct: how many of its instances are being made inside each other

    // `Container<long>`: an interface of its own, made from the template's declaration with T read as long.
    std::map<std::pair<int, std::vector<const Type*>>, int> ifaceInst;
    const Type* InstIface(int templ, const std::vector<const Type*>& args, const std::string& at = "") {
        auto key = std::make_pair(templ, args);
        auto it = ifaceInst.find(key);
        if (it != ifaceInst.end()) return P.ifaces[static_cast<std::size_t>(it->second)].type;
        // design note 122: `interface Ranked<T: Ordered>`: the type arguments meet the interface's own constraints
        NeedConstraints(P.ifaces[static_cast<std::size_t>(templ)].decl->typeParams, args,
                        P.ifaces[static_cast<std::size_t>(templ)].module, P.ifaces[static_cast<std::size_t>(templ)].name, at);
        const IfaceInfo& tp = P.ifaces[static_cast<std::size_t>(templ)];
        auto decl = std::make_shared<InterfaceDecl>();
        decl->name = tp.decl->name;
        decl->line = tp.decl->line;
        decl->col = tp.decl->col;
        decl->isPublic = tp.decl->isPublic;
        decl->base = tp.decl->base;
        decl->moreBases = tp.decl->moreBases;
        for (const FuncDecl& m : tp.decl->methods) decl->methods.push_back(CloneFunc(m));
        IfaceInfo ii;
        ii.name = tp.name + "<" + ArgNames(args) + ">";
        ii.module = tp.module;
        ii.decl = decl.get();
        ii.ownDecl = decl;
        ii.templ = templ;
        ii.tbind = Bindings(tp.decl->typeParams, args);
        auto ty = std::make_unique<Type>();
        ty->kind = Type::Kind::Iface;
        ty->name = ii.name;
        ty->size = 16;
        ty->align = 8;
        const int id = static_cast<int>(P.ifaces.size());
        ty->ifaceId = id;
        ii.type = ty.get();
        P.typeStore.push_back(std::move(ty));
        P.ifaces.push_back(std::move(ii));
        ifaceInst[key] = id;
        InFile(ScopeOf(P.ifaces[static_cast<std::size_t>(id)].module).file, [&] { IfaceMethods(P.ifaces[static_cast<std::size_t>(id)]); });
        return P.ifaces[static_cast<std::size_t>(id)].type;
    }

    const Type* InstStruct(int templ, const std::vector<const Type*>& args) {
        auto key = std::make_pair(templ, args);
        auto it = structInst.find(key);
        if (it != structInst.end()) return P.structs[static_cast<std::size_t>(it->second)].type;
        const StructInfo& tp = P.structs[static_cast<std::size_t>(templ)];
        NeedConstraints(tp.decl->typeParams, args, tp.module, tp.name, "");
        if (tp.module == "okay.sync") CheckSyncInstance(tp.module + "." + tp.name, args);  // design note 30
        else
            for (const Type* a : args) GuardStays(a, tp.name + "<" + a->name + ">", instLine_, instCol_);
        auto decl = std::make_shared<StructDecl>();
        decl->name = tp.decl->name;
        decl->line = tp.decl->line;
        decl->col = tp.decl->col;
        decl->isPublic = tp.decl->isPublic;
        decl->isClass = tp.decl->isClass;
        decl->isShareable = tp.decl->isShareable;
        decl->fields = CloneFields(tp.decl->fields);
        for (const FuncDecl& m : tp.decl->methods) decl->methods.push_back(CloneFunc(m));
        decl->props = CloneProps(tp.decl->props);  // design note 75
        decl->implements = tp.decl->implements;  // read with the instance's type arguments (Implements)
        decl->attrs = tp.decl->attrs;
        StructInfo si;
        si.name = tp.name + "<" + ArgNames(args) + ">";
        if (tp.module == "okay.core" && tp.name.compare(0, 5, "Tuple") == 0) si.name = "(" + ArgNames(args) + ")";  // round E6
        si.module = tp.module;
        si.decl = decl.get();
        si.ownDecl = decl;
        si.templ = templ;
        si.targs = args;
        si.tbind = Bindings(tp.decl->typeParams, args);
        si.isClass = tp.decl->isClass;
        si.isShareable = tp.decl->isShareable;
        auto t = std::make_unique<Type>();
        t->kind = Type::Kind::Struct;
        t->name = si.name;
        if (si.isClass) {
            t->isClass = true;
            t->shareable = si.isShareable;
            t->size = 8;
            t->align = 8;
        }
        int id = static_cast<int>(P.structs.size());
        t->structId = id;
        si.type = t.get();
        P.typeStore.push_back(std::move(t));
        P.structs.push_back(std::move(si));
        structInst[key] = id;
        const ModScope& ms = ScopeOf(P.structs[static_cast<std::size_t>(id)].module);
        // Design note 122: an instance whose fields or method signatures name a bigger instance of the same generic
        // (`function Doubled(this) -> Fixed<T, N * 2>`, `-> W<W<T>>`) would make instances without end, since each
        // instance's methods are declared when it is made; stop with a message after 16 (real code nests one or two).
        struct Nest {
            std::map<int, int>& m;
            int k;
            ~Nest() { --m[k]; }
        } nest{instNest_, templ};
        if (++instNest_[templ] > 16)
            Fail("OS2240", instLine_, instCol_,
                 "`" + P.structs[static_cast<std::size_t>(templ)].name + "` would be made for ever bigger type arguments (now " +
                     P.structs[static_cast<std::size_t>(id)].name + "): a field or a method's parameter or result names a "
                     "bigger instance of its own struct, and each instance's methods are declared when it is made; make "
                     "that method a function outside the struct (a generic function's copies are made only when called)");
        Layout(id);
        for (const FuncDecl& md : P.structs[static_cast<std::size_t>(id)].ownDecl->methods) DeclareMethod(id, md, ms);
        for (const GenericExt& ge : genericExts_)  // round E6: `extend Template<T> { .. }`
            if (ge.templ == templ) ApplyGenericExt(id, ge);
        // an instance made once signatures are known checks its interfaces now; earlier ones wait for Run's pass
        if (signaturesDone) InFile(ms.file, [&] { Implements(id); });
        return P.structs[static_cast<std::size_t>(id)].type;
    }

    const Type* InstEnum(int templ, const std::vector<const Type*>& args) {
        auto key = std::make_pair(templ, args);
        auto it = enumInst.find(key);
        if (it != enumInst.end()) return P.enums[static_cast<std::size_t>(it->second)].type;
        const EnumInfo& tp = P.enums[static_cast<std::size_t>(templ)];
        for (const Type* a : args) GuardStays(a, tp.name + "<" + a->name + ">", instLine_, instCol_);
        auto decl = std::make_shared<EnumDecl>();
        decl->name = tp.decl->name;
        decl->line = tp.decl->line;
        decl->col = tp.decl->col;
        decl->isPublic = tp.decl->isPublic;
        decl->base = CloneType(tp.decl->base.get());
        decl->attrs = tp.decl->attrs;
        for (const VariantDecl& v : tp.decl->variants) {
            VariantDecl c;
            c.name = v.name;
            c.line = v.line;
            c.col = v.col;
            c.fields = CloneFields(v.fields);
            c.value = CloneExpr(v.value.get());
            c.attrs = v.attrs;
            decl->variants.push_back(std::move(c));
        }
        EnumInfo ei;
        ei.name = tp.name + "<" + ArgNames(args) + ">";
        ei.module = tp.module;
        ei.decl = decl.get();
        ei.ownDecl = decl;
        ei.templ = templ;
        ei.targs = args;
        ei.tbind = Bindings(tp.decl->typeParams, args);
        auto t = std::make_unique<Type>();
        t->kind = Type::Kind::Enum;
        t->name = ei.name;
        for (const VariantDecl& v : decl->variants) t->payload = t->payload || !v.fields.empty();
        int id = static_cast<int>(P.enums.size());
        t->enumId = id;
        ei.type = t.get();
        P.typeStore.push_back(std::move(t));
        P.enums.push_back(std::move(ei));
        enumInst[key] = id;
        LayoutEnum(id);
        return P.enums[static_cast<std::size_t>(id)].type;
    }

    // Design note 112: how deeply a type nests type arguments and element types (`W<W<int>>` is 2, `List<int>[]` 2).
    // A generic that calls itself with a bigger type each time (`Deep(W<T> { .. })` inside `Deep<T>`, polymorphic
    // recursion) would make instances without end; kMaxInstanceDepth stops it with a message. Real code nests a few
    // levels.
    static constexpr int kMaxInstanceDepth = 32;
    int TypeDepth(const Type* t, int limit) const {
        if (!t || limit <= 0) return 0;
        int inner = 0;
        if (t->elem) inner = TypeDepth(t->elem, limit - 1);
        const std::vector<const Type*>* targs = nullptr;
        if (t->kind == Type::Kind::Struct && t->structId >= 0) targs = &P.structs[static_cast<std::size_t>(t->structId)].targs;
        if (t->kind == Type::Kind::Enum && t->enumId >= 0) targs = &P.enums[static_cast<std::size_t>(t->enumId)].targs;
        if (targs)
            for (const Type* a : *targs) inner = std::max(inner, TypeDepth(a, limit - 1));
        for (const Type* a : t->fparams) inner = std::max(inner, TypeDepth(a, limit - 1));
        if (t->fresult) inner = std::max(inner, TypeDepth(t->fresult, limit - 1));
        const bool wraps = t->elem || (targs && !targs->empty()) || t->kind == Type::Kind::Func;
        return inner + (wraps ? 1 : 0);
    }
    void InstanceDepthCheck(const Expr& at, int templ, const std::vector<const Type*>& args) {
        int depth = 0;
        for (const Type* a : args) depth = std::max(depth, TypeDepth(a, kMaxInstanceDepth + 2));
        if (depth <= kMaxInstanceDepth) return;
        // the chain: the instances of this generic made so far, in the order they were made (the first three)
        std::vector<int> made;
        for (const auto& kv : funcInst)
            if (kv.first.first == templ) made.push_back(kv.second);
        std::sort(made.begin(), made.end());
        std::string chain;
        for (std::size_t i = 0; i < made.size() && i < 3; ++i)
            chain += P.funcs[static_cast<std::size_t>(made[i])].display + " -> ";
        const FuncInfo& tp = P.funcs[static_cast<std::size_t>(templ)];
        Fail("OS2240", at.line, at.col,
             "`" + tp.name + "` would be made for a type nested more than " + std::to_string(kMaxInstanceDepth) +
                 " levels deep (" + chain + "...): a generic function that calls itself with a bigger type each time "
                 "never runs out of instances to make; call it with the same type (or a fixed one)");
    }

    // An instance of the generic function `templ`; `at` says where it was first used (for messages).
    int InstFunc(int templ, const std::vector<const Type*>& args, const std::string& at) {
        auto key = std::make_pair(templ, args);
        auto it = funcInst.find(key);
        if (it != funcInst.end()) {
            // a real call uses it too (not one in a body that is itself only checked, design note 211)
            const FuncInfo* o = Outermost();
            if (!at.empty() && !(o && o->templateCheck)) P.funcs[static_cast<std::size_t>(it->second)].templateCheck = false;
            return it->second;
        }
        const FuncInfo& tp = P.funcs[static_cast<std::size_t>(templ)];
        NeedConstraints(tp.decl->typeParams, args, tp.module, tp.name, at, &tp.tbind);
        auto decl = std::make_shared<FuncDecl>(CloneFunc(*tp.decl));
        decl->typeParams.clear();
        FuncInfo fi;
        fi.name = tp.name;
        // round E6: a lambda's own type is not named (`Twice<long>`, not `Twice<long, (long) => long>`); the symbol of
        // such an instance ends in `$n`, which a panic's trace leaves out, as for the copies Specialize makes
        std::vector<const Type*> shown;
        bool lambdaArg = false;
        for (const Type* a : args) {
            if (a->plainFn) lambdaArg = true;
            else shown.push_back(a);
        }
        const std::string targsShown = shown.empty() ? "" : "<" + ArgNames(shown) + ">";
        fi.display = tp.name + targsShown;
        fi.module = tp.module;
        fi.file = tp.file;
        fi.decl = decl.get();
        fi.ownDecl = decl;
        fi.isUnsafe = tp.isUnsafe;
        fi.tbind = Bindings(tp.decl->typeParams, args);
        if (tp.methodOf >= 0) {  // round E6 (X10): a method's own type parameters, beside its struct's (and Self)
            fi.methodOf = tp.methodOf;
            fi.display = tp.display + targsShown;
            fi.defaultOf = tp.defaultOf;
            for (const auto& b : tp.tbind) fi.tbind.insert(b);
        }
        fi.symbol = UniqueSymbol(tp.module + "." + fi.display + (lambdaArg ? "$" + std::to_string(++lambdaInsts_) : ""));
        fi.usedAt = at;
        if (!metaItems_.empty()) {  // round E4: made for one field of a meta loop
            std::string module;
            DescribeMeta(metaItems_.back(), fi.originText, fi.originLine, fi.originCol, module);
            fi.originFile = ScopeOf(module).file;
        } else if (const FuncInfo* o = Outermost(); o && !o->originText.empty()) {
            fi.originText = o->originText;
            fi.originFile = o->originFile;
            fi.originLine = o->originLine;
            fi.originCol = o->originCol;
        }
        int id = static_cast<int>(P.funcs.size());
        P.funcs.push_back(std::move(fi));
        funcInst[key] = id;
        FuncInfo& f = P.funcs[static_cast<std::size_t>(id)];
        // A copy made for a lambda of a body that is only checked against its constraints (templateCheck, never
        // compiled) is never compiled either: its lambda has no code (design note 211; `Start(() => ..)` inside a
        // `thread.Scope` lambda of a constrained generic left "missing symbol ..lambda#2" at link time).
        if (const FuncInfo* o = Outermost(); lambdaArg && o && o->templateCheck) f.templateCheck = true;
        InFile(f.file, [&] { InInstance(f, [&] { Signature(f); }); });
        return id;
    }

    // Work out type parameters from a pattern written with them (`List<T>`, `ptr<T>`, `T[]`) and the actual type.
    // Fills `out` for the parameters it can; a mismatch is left for the argument check to report.
    void Unify(const TypeRef& pat, const Type* actual, const std::vector<TypeParam>& tps, const ModScope& ms,
               std::map<std::string, const Type*>& out) {
        switch (pat.kind) {
        case TypeRef::Kind::Ptr:
            if (actual->kind == Type::Kind::Ptr) Unify(*pat.elem, actual->elem, tps, ms, out);
            return;
        case TypeRef::Kind::Slice:
        case TypeRef::Kind::Array:
            if (actual->kind == Type::Kind::Array || actual->kind == Type::Kind::Slice) Unify(*pat.elem, actual->elem, tps, ms, out);
            // `T[N]` given an array of 4: N is 4 (design note 122)
            if (pat.kind == TypeRef::Kind::Array && actual->kind == Type::Kind::Array && !actual->simd && !actual->indexEnum &&
                pat.size && pat.size->kind == ExprKind::Name)
                for (const TypeParam& tp : tps)
                    if (tp.isConst && tp.name == pat.size->text && !out.count(tp.name))
                        out[tp.name] = ConstArgOf(ConstParamType(tp, ms), actual->count);
            return;
        case TypeRef::Kind::Value: return;  // `Fixed<T, N * 2>`: N is not worked out from a sum
        case TypeRef::Kind::Func:
            if (actual->kind != Type::Kind::Func || actual->fparams.size() != pat.args.size()) return;
            for (std::size_t i = 0; i < pat.args.size(); ++i) Unify(*pat.args[i], actual->fparams[i], tps, ms, out);
            if (pat.elem) Unify(*pat.elem, actual->fresult, tps, ms, out);
            if (pat.error && actual->ferror) Unify(*pat.error, actual->ferror, tps, ms, out);  // `throws E` (design note 71)
            return;
        case TypeRef::Kind::Named: break;
        }
        if (pat.args.empty()) {
            for (const TypeParam& tp : tps)
                if (tp.name == pat.name && !out.count(tp.name) && tp.isConst == (actual->kind == Type::Kind::Value))
                    out[tp.name] = actual;
            return;
        }
        const std::vector<const Type*>* targs = nullptr;
        int templ = -1;
        if (actual->kind == Type::Kind::Struct) {
            templ = P.structs[static_cast<std::size_t>(actual->structId)].templ;
            targs = &P.structs[static_cast<std::size_t>(actual->structId)].targs;
            if (templ >= 0 && FindNamed(pat.name, ms, kFindStruct, pat.line, pat.col) != templ) return;
        } else if (actual->kind == Type::Kind::Enum) {
            templ = P.enums[static_cast<std::size_t>(actual->enumId)].templ;
            targs = &P.enums[static_cast<std::size_t>(actual->enumId)].targs;
            if (templ >= 0 && FindNamed(pat.name, ms, kFindEnum, pat.line, pat.col) != templ) return;
        }
        if (templ < 0 || !targs || targs->size() != pat.args.size()) return;
        for (std::size_t i = 0; i < pat.args.size(); ++i) Unify(*pat.args[i], (*targs)[i], tps, ms, out);
    }

    // ---- declarations
    // okay.dylib (design note 60) loads libraries with the system's loader: kernel32's LoadLibraryW on Windows, the C
    // library's dlopen on Linux. A linux-x64 program that imports it is hosted (Program::hosted: it starts through the C
    // library). A linux-arm64 program OkayScript writes has no C library (it is static, design note 8), so there
    // okay.dylib is for objects (`--emit obj`) linked into a C or C++ program; the import says so, at its line.
    // Library modules a target cannot have, refused at the import: okay.web is the web page of a wasm32 program
    // (OS2265); okay.dylib needs a system loader (below).
    void ImportsTheTargetLacks(const ModuleFile& file) {
        if (target != native::Target::Wasm32)
            for (const ImportDecl& im : file.imports)
                if (im.path == "okay.web")
                    Fail("OS2265", im.line, im.col,
                         "okay.web is the web page a program built with `--target wasm32` runs in; this build is for " +
                             std::string(TargetName(target)) + " (docs/design/okayscript_wasm.md)");
        // wasm32: okay.dylib's Open says there is nothing to load (okay/dylib.okay), so modules built on it (okay.crypto,
        // okay.tls) can have wasm32 paths of their own
        if (target == native::Target::WindowsX64 || target == native::Target::Wasm32 || P.objectMode || P.hosted) return;
        for (const ImportDecl& im : file.imports)
            if (im.path == "okay.dylib")
                Fail("OS2040", im.line, im.col,
                     "okay.dylib loads libraries with the C library's dlopen on Linux, and a linux-arm64 program built by "
                     "OkayScript has no C library yet: build an object with `--emit obj` and link it into a C or C++ "
                     "program, or build for linux-x64 (there the program starts through the C library) or windows-x64");
    }
    void Declare(ModScope& ms, const ModuleFile& file) {
        for (const ImportDecl& im : file.imports) {
            std::string alias = im.alias;
            if (alias.empty()) alias = im.path.substr(im.path.rfind('.') + 1);
            if (ms.imports.count(alias))
                Fail("OS2004", im.line, im.col, "the name `" + alias + "` is already used by another import");
            if (im.path != kArchModule) {
                bool known = false;
                for (const ModScope& other : mods)
                    if (other.name == im.path) known = true;
                if (!known) Fail("OS2027", im.line, im.col, "cannot find module `" + im.path + "`");
            }
            ms.imports[alias] = im.path;
        }
        DeclareAttributes(ms, file);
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
            si.isGeneric = !sd.typeParams.empty();
            si.isClass = sd.isClass;
            si.isShareable = sd.isShareable;
            auto t = std::make_unique<Type>();
            t->kind = Type::Kind::Struct;
            t->name = sd.name;
            t->structId = static_cast<int>(P.structs.size());
            if (sd.isClass) {  // a reference: one word (design note 38)
                t->isClass = true;
                t->shareable = sd.isShareable;
                t->size = 8;
                t->align = 8;
            }
            si.type = t.get();
            P.typeStore.push_back(std::move(t));
            int id = static_cast<int>(P.structs.size());
            ms.structs[sd.name] = id;
            P.structs.push_back(std::move(si));
            bool inits = false;
            for (const FieldDecl& fd : sd.fields) inits = inits || fd.init != nullptr;
            bool hasInitMethod = false;
            for (const FuncDecl& md : sd.methods) hasInitMethod = hasInitMethod || md.name == "$init";
            if (inits && !hasInitMethod) const_cast<StructDecl&>(sd).methods.push_back(MakeInitMethod(sd));
            if (!sd.typeParams.empty()) continue;  // a template: its instances get the methods
            for (const FuncDecl& md : sd.methods) DeclareMethod(id, md, ms);
        }
        for (const InterfaceDecl& id : file.interfaces) {
            int prev = 0;
            if (ms.structs.count(id.name)) prev = P.structs[static_cast<std::size_t>(ms.structs[id.name])].decl->line;
            if (ms.ifaces.count(id.name)) prev = P.ifaces[static_cast<std::size_t>(ms.ifaces[id.name])].decl->line;
            if (prev) Fail("OS2004", id.line, id.col, "`" + id.name + "` is already defined (line " + std::to_string(prev) + ")");
            IfaceInfo ii;
            ii.name = id.name;
            ii.module = ms.name;
            ii.decl = &id;
            ii.isGeneric = !id.typeParams.empty();
            auto t = std::make_unique<Type>();
            t->kind = Type::Kind::Iface;
            t->name = id.name;
            t->size = 16;
            t->align = 8;
            t->ifaceId = static_cast<int>(P.ifaces.size());
            ii.type = t.get();
            P.typeStore.push_back(std::move(t));
            ms.ifaces[id.name] = static_cast<int>(P.ifaces.size());
            P.ifaces.push_back(std::move(ii));
        }
        for (const EnumDecl& ed : file.enums) {
            int prev = 0;
            if (ms.structs.count(ed.name)) prev = P.structs[static_cast<std::size_t>(ms.structs[ed.name])].decl->line;
            if (ms.enums.count(ed.name)) prev = P.enums[static_cast<std::size_t>(ms.enums[ed.name])].decl->line;
            if (prev) Fail("OS2004", ed.line, ed.col, "`" + ed.name + "` is already defined (line " + std::to_string(prev) + ")");
            EnumInfo ei;
            ei.name = ed.name;
            ei.module = ms.name;
            ei.decl = &ed;
            ei.isGeneric = !ed.typeParams.empty();
            auto t = std::make_unique<Type>();
            t->kind = Type::Kind::Enum;
            t->name = ed.name;
            for (const VariantDecl& v : ed.variants) t->payload = t->payload || !v.fields.empty();
            t->enumId = static_cast<int>(P.enums.size());
            ei.type = t.get();
            P.typeStore.push_back(std::move(t));
            ms.enums[ed.name] = static_cast<int>(P.enums.size());
            P.enums.push_back(std::move(ei));
        }
        DeclareAliases(ms, file);
        for (const FuncDecl& fd : file.funcs) {
            auto dup = ms.funcs.find(fd.name);
            if (dup != ms.funcs.end())
                Fail("OS2004", fd.line, fd.col,
                     "`" + fd.name + "` is already defined (line " +
                         std::to_string(P.funcs[static_cast<std::size_t>(dup->second)].decl->line) + ")");
            FuncInfo fi;
            fi.name = fd.name;
            fi.display = fd.name;
            fi.module = ms.name;
            fi.file = ms.file;
            fi.decl = &fd;
            fi.isUnsafe = fd.isUnsafe;
            fi.isGeneric = !fd.typeParams.empty();
            fi.symbol = (ms.file == 0 && fd.name == "main" && !P.objectMode) ? "main" : ms.name + "." + fd.name;
            // In the standard library of a windows-x64 program an `extern "C"` function is a kernel32.dll function
            // (design note 28: okay.os.layer's Windows file is written with them); the executable or object imports it.
            // A program's own `extern "C"` is still for objects only. `okayscript_*` functions in the standard library
            // (the panic hook, design note 58) come from the C or C++ program the object is linked into, not kernel32.
            const bool kernel32 = fd.cExtern && target == Target::WindowsX64 && IsLibraryModule(ms.name) &&
                                  fd.name.compare(0, 11, "okayscript_") != 0;
            // A hosted program (Program::hosted): the standard library's `extern "C"` functions are the C library's.
            const bool libc = fd.cExtern && P.hosted && IsLibraryModule(ms.name);
            // wasm32: an `extern "C"` function is a JavaScript function the page gives the loader (options.imports)
            if (fd.cExtern && !CObject() && !kernel32 && !libc && target != Target::Wasm32)
                Fail("OS2040", fd.line, fd.col,
                     "`extern \"C\"` functions are linked in by a C or C++ program: build an object with `--emit obj`");
            // windows-x64 and linux-arm64: objects only (sections 33 and 37: the Microsoft x64 convention, or AAPCS64's
            // edge stubs, at the edge of an object).
            if ((fd.cExport || fd.cExtern) && !fd.typeParams.empty())
                Fail("OS2040", fd.line, fd.col,
                     "a generic function has no one C signature: `export \"C\"` a function with fixed types that calls it");
            if (fd.cExport || fd.cExtern) CSymbol(fd, ms, fi, kernel32);
            symbols.insert(fi.symbol);
            ms.funcs[fd.name] = static_cast<int>(P.funcs.size());
            P.funcs.push_back(std::move(fi));
        }
        for (const GlobalDecl& gd : file.globals) {
            int prevLine = 0;
            if (ms.structs.count(gd.name)) prevLine = P.structs[static_cast<std::size_t>(ms.structs[gd.name])].decl->line;
            else if (ms.funcs.count(gd.name)) prevLine = P.funcs[static_cast<std::size_t>(ms.funcs[gd.name])].decl->line;
            else if (ms.consts.count(gd.name)) prevLine = P.consts[static_cast<std::size_t>(ms.consts[gd.name])].decl->line;
            else if (ms.globals.count(gd.name)) prevLine = P.globals[static_cast<std::size_t>(ms.globals[gd.name])].decl->line;
            if (prevLine)
                Fail("OS2004", gd.line, gd.col, "`" + gd.name + "` is already defined (line " + std::to_string(prevLine) + ")");
            if (gd.isConst) {
                ConstInfo ci;
                ci.name = gd.name;
                ci.module = ms.name;
                ci.file = ms.file;
                ci.decl = &gd;
                ci.line = gd.line;
                ms.consts[gd.name] = static_cast<int>(P.consts.size());
                P.consts.push_back(std::move(ci));
            } else {
                GlobalInfo gi;
                gi.name = gd.name;
                gi.module = ms.name;
                gi.symbol = ms.name + "." + gd.name;
                gi.file = ms.file;
                gi.decl = &gd;
                ms.globals[gd.name] = static_cast<int>(P.globals.size());
                P.globals.push_back(std::move(gi));
            }
        }
    }

    // design note 123: the function a --freestanding program starts at (`--entry NAME`): a plain function of the program
    // file with no parameters, no result and no error. An executable needs one; an object may name one.
    void FreestandingEntry() {
        const ModuleFile& prog = *P.files[0];
        if (P.entry.empty()) {
            if (P.freestandingExe)
                InFile(0, [&] {
                    Fail("OS2242", prog.line, prog.col,
                         "a --freestanding executable has no main: name the function it starts at with `--entry NAME` "
                         "(or build an object with `--emit obj`)");
                });
            return;
        }
        const ModScope& ms = ScopeOf(prog.name);
        auto it = ms.funcs.find(P.entry);
        if (it == ms.funcs.end())
            InFile(0, [&] {
                Fail("OS2242", prog.line, prog.col,
                     "`--entry " + P.entry + "`: this file has no function `" + P.entry + "` (the entry point of a "
                     "--freestanding program is a function of the file built)");
            });
        const FuncInfo& f = P.funcs[static_cast<std::size_t>(it->second)];
        InFile(0, [&] {
            if (f.isGeneric || !f.params.empty() || f.result != voidT || f.error || f.cAbi || f.methodOf >= 0)
                Fail("OS2242", f.decl->line, f.decl->col,
                     "`" + P.entry + "` is the entry point of a --freestanding program: nothing calls it but the start "
                     "code, so it takes no parameters and returns nothing (`function " + P.entry + "()`)");
        });
        P.entryFn = it->second;
    }
    // An object for other code to link (`--emit obj`; a --freestanding executable is not one, design note 123).
    bool CObject() const { return P.objectMode && !P.freestandingExe; }
    // An `export "C"` or `extern "C"` function's C symbol: its own name (one C function of a name), where C functions may
    // be (sections 21, 33 and 37). Also for the functions of `export "C"` lists (round E8).
    void CSymbol(const FuncDecl& fd, const ModScope& ms, FuncInfo& fi, bool kernel32) {
        // A module's C interface (an `export "C"` function or list in a file the program imports) does not keep a
        // windows-x64 or linux-arm64 program that imports the module from building: no C program calls into an
        // executable, so there it is an ordinary function with no C symbol (design note 89). In the program's own file
        // it is still a mistake, below.
        if (!kernel32 && target != Target::LinuxX64 && !CObject() && fd.cExport && !fd.cExtern && ms.file != 0) {
            fi.symbol = ms.name + "." + fd.name;
            return;
        }
        // wasm32: the program's `export "C"` functions are the module's exports for JavaScript, its `extern "C"` ones
        // JavaScript functions it imports (docs/design/okayscript_wasm.md, "JavaScript interop")
        if (!kernel32 && target != Target::LinuxX64 && target != Target::Wasm32 && !CObject())
            Fail("OS2040", fd.line, fd.col,
                 "`export \"C\"` and `extern \"C\"` are for linux-x64 and wasm32, and for linux-arm64 and windows-x64 "
                 "objects (`--emit obj`) (sections 21, 33 and 37)");
        if (target == Target::Wasm32) {
            const std::size_t count = fd.params.size();
            if (fd.variadic)
                Fail("OS2264", fd.line, fd.col,
                     "a JavaScript function on wasm32 takes a fixed list of values: no C `...` at the JavaScript boundary");
            if (count > 6)
                Fail("OS2264", fd.line, fd.col,
                     "a function at the JavaScript boundary on wasm32 takes at most 6 parameters (it has " +
                         std::to_string(count) + "); pass a pointer to a struct of them");
        }
        auto prev = cSymbols.find(fd.name);
        if (prev != cSymbols.end())
            Fail("OS2042", fd.line, fd.col, "the C name `" + fd.name + "` is already used (" + prev->second + ")");
        cSymbols[fd.name] = ms.name + " line " + std::to_string(fd.line);
        fi.symbol = fd.name;
        fi.cAbi = true;
        fi.isExtern = fd.cExtern;
        fi.kernel32 = kernel32;
    }

    // ---- `export "C"` lists (round E8, X27)
    // `export "C" "okay_vec3_" { add = Vec3.Plus, dot = Dot }`: for each entry an `export "C"` function named the prefix
    // and the entry's name, made here as if written by hand (then checked and lowered as one), after every signature and
    // interface default body is known (so `Vec3.Plus` from math.Fieldwise is found). Its C parameters, in order: a
    // method's `this` (the struct by value; `ptr<T>` for `ref this`), then each parameter: by value, `ptr<T>` for `ref`,
    // and `ptr<T>` and an `unsigned long` count for a slice `T[]`. Its body checks each pointer (a null one, or a null
    // slice with a count above 0, is a panic that names the entry and the parameter) and calls the target with the
    // places and slices they give. Only a function or method of this module (OS2180); not a generic, a constructor or
    // destructor, a C function, one that throws or has a `ref` result (OS2181); the types are checked as for any
    // `export "C"` (OS2041), at the entry.
    void ExportLists(const ModScope& msc, const ModuleFile& file) {
        ModScope& ms = const_cast<ModScope&>(msc);
        for (const ExportList& l : file.exportLists) {
            bool okPrefix = !l.prefix.empty() && !std::isdigit(static_cast<unsigned char>(l.prefix[0]));
            for (char c : l.prefix) okPrefix = okPrefix && (std::isalnum(static_cast<unsigned char>(c)) || c == '_');
            if (!okPrefix)
                Fail("OS2180", l.line, l.col, "the prefix \"" + l.prefix + "\" is not the start of a C name (letters, digits "
                                              "and '_', not a digit first)");
            for (const ExportListEntry& en : l.entries) ExportEntryFunc(ms, l, en);
        }
    }
    void ExportEntryFunc(ModScope& ms, const ExportList& l, const ExportListEntry& en) {
        const std::string cname = l.prefix + en.name;
        const std::string shown = en.target.size() == 1 ? en.target[0] : en.target[0] + "." + en.target[1];
        auto refuse = [&](const char* code, const std::string& why) {
            Fail(code, en.targetLine, en.targetCol, "`" + cname + " = " + shown + "`: " + why);
        };
        int gi = -1;
        if (en.target.size() == 1) {
            auto it = ms.funcs.find(en.target[0]);
            if (it == ms.funcs.end())
                refuse("OS2180", "no function `" + en.target[0] + "` in this module (an `export \"C\"` list names functions "
                                 "and methods of its own module)");
            gi = it->second;
        } else {
            auto st = ms.structs.find(en.target[0]);
            if (st == ms.structs.end() && ms.imports.count(en.target[0]))
                refuse("OS2180", "`" + en.target[0] + "` is another module: an `export \"C\"` list names functions and methods "
                                 "of its own module (write a function here that calls it, and list that)");
            if (st == ms.structs.end())
                refuse("OS2180", "no struct `" + en.target[0] + "` in this module (an `export \"C\"` list names functions "
                                 "and methods of its own module)");
            const StructInfo& si = P.structs[static_cast<std::size_t>(st->second)];
            if (si.isGeneric) refuse("OS2181", si.name + " is generic: it has no one C signature");
            if (en.target[1] == "Init" || en.target[1] == "Cleanup")
                refuse("OS2181", "a constructor or destructor is not called by name: export a function that makes or ends the value");
            auto m = si.methods.find(en.target[1]);
            if (m == si.methods.end()) refuse("OS2180", si.name + " has no method `" + en.target[1] + "`");
            gi = m->second;
        }
        {
            const FuncInfo& g = P.funcs[static_cast<std::size_t>(gi)];
            if (g.isGeneric) refuse("OS2181", "a generic function has no one C signature (list a function with fixed types that calls it)");
            if (g.cAbi) refuse("OS2181", "`" + shown + "` is already a C function");
            if (g.error)
                refuse("OS2181", "`" + shown + "` throws " + g.error->name + ", which C cannot see (export a function that "
                                 "catches it and returns a number)");
            if (g.refResult) refuse("OS2181", "a `ref` result cannot cross the C boundary (export a function that returns a pointer)");
            if (ContainsSlice(g.result)) refuse("OS2181", "a slice result cannot cross the C boundary (return a count and fill a slice C gives)");
        }
        Expr at = MakeNode(ExprKind::Name, en.line, en.col);
        auto d = std::make_shared<FuncDecl>();
        d->name = cname;
        d->line = en.line;
        d->col = en.col;
        d->cExport = true;
        d->body = QStmt(StmtKind::Block, at);
        std::vector<std::unique_ptr<Stmt>> checks;  // in `unsafe`: the null pointer checks, then the call
        std::vector<std::unique_ptr<Expr>> args;
        std::unique_ptr<Expr> recv;
        auto param = [&](const std::string& name, const Type* t) {
            Param p;
            p.name = name;
            p.line = en.line;
            p.col = en.col;
            p.type = TypeRefOf(t, en.line, en.col);
            d->params.push_back(std::move(p));
        };
        auto nullPanic = [&](std::unique_ptr<Expr> bad, const std::string& what) {
            auto call = std::make_unique<Expr>(MakeNode(ExprKind::Call, en.line, en.col));
            call->kids.push_back(QName("panic", at));
            call->kids.push_back(MetaLiteral(ExprKind::Str, at, cname + ": " + what));
            std::vector<std::unique_ptr<Stmt>> then;
            then.push_back(QExprStmt(std::move(call), at));
            checks.push_back(QIf(std::move(bad), std::move(then), {}, false, at));
        };
        auto isNull = [&](const std::string& name) { return QBin("==", CastTo(QName(name, at), "unsigned long"), MetaLiteral(ExprKind::Int, at, "0"), at); };
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(gi)];
        const std::vector<const Type*> gparams = g.params;
        const std::vector<ParamMode> gmodes = g.modes;
        const Type* gresult = g.result;
        const bool method = g.methodOf >= 0;
        for (std::size_t i = 0; i < gparams.size(); ++i) {
            const Type* t = gparams[i];
            const bool self = method && i == 0;
            const std::string name = self ? "$this" : g.decl->params[i - (method ? 1 : 0)].name;
            std::unique_ptr<Expr> arg;
            if (t->kind == Type::Kind::Slice) {  // a pointer and a count
                const std::string count = name + "$count";
                param(name, PtrTo(t->elem));
                param(count, u64);
                nullPanic(QBin("&&", isNull(name), QBin(">", QName(count, at), MetaLiteral(ExprKind::Int, at, "0"), at), at),
                          "`" + name + "` is a null pointer with a count above 0");
                arg = MetaLiteral(ExprKind::Slice, at, "");
                arg->kids.push_back(QName(name, at));
                arg->kids.push_back(MetaLiteral(ExprKind::Int, at, "0"));
                arg->kids.push_back(QName(count, at));
            } else if (gmodes[i] == ParamMode::Ref && !t->isClass) {  // a pointer to the place
                param(name, PtrTo(t));
                nullPanic(isNull(name), "`" + (self ? std::string("this") : name) + "` is a null pointer");
                arg = MetaLiteral(ExprKind::Index, at, "");
                arg->kids.push_back(QName(name, at));
                arg->kids.push_back(MetaLiteral(ExprKind::Int, at, "0"));
                if (!self) arg->refArg = true;
            } else {
                param(name, t);
                arg = QName(name, at);
            }
            if (self) recv = std::move(arg);
            else args.push_back(std::move(arg));
        }
        if (gresult != voidT) d->result = TypeRefOf(gresult, en.line, en.col);
        std::unique_ptr<Expr> call;
        if (method) {
            call = QCall(std::move(recv), en.target[1], std::move(args), at);
        } else {
            call = std::make_unique<Expr>(MakeNode(ExprKind::Call, en.line, en.col));
            call->kids.push_back(QName(en.target[0], at));
            for (auto& a : args) call->kids.push_back(std::move(a));
        }
        auto last = QStmt(gresult != voidT ? StmtKind::Return : StmtKind::ExprStmt, at);
        last->expr = std::move(call);
        checks.push_back(std::move(last));
        auto un = QBlock(std::move(checks), at);
        un->kind = StmtKind::Unsafe;
        d->body->body.push_back(std::move(un));
        // declared as `export "C" function <cname>(..)` would be
        if (ms.funcs.count(cname) || ms.structs.count(cname) || ms.globals.count(cname) || ms.consts.count(cname))
            Fail("OS2004", en.line, en.col, "`" + cname + "` is already defined in this module");
        FuncInfo fi;
        fi.name = cname;
        fi.display = cname;
        fi.module = ms.name;
        fi.file = ms.file;
        fi.decl = d.get();
        fi.ownDecl = d;
        CSymbol(*d, ms, fi, false);
        symbols.insert(fi.symbol);
        const int idx = static_cast<int>(P.funcs.size());
        ms.funcs[cname] = idx;
        P.funcs.push_back(std::move(fi));
        Signature(P.funcs[static_cast<std::size_t>(idx)]);
    }

    // A method of struct `sid` (a non-generic struct, or an instance of a generic one): a function whose first
    // parameter is `this`, named "Struct.Method" in messages and "module.Struct.Method" in the executable.
    // A function's name in messages: `P.constructor` and `P.destructor` for those two, else the name as written.
    static std::string ShownName(const FuncInfo& f) {
        return f.methodOf >= 0 && (f.decl->name == "Init" || f.decl->name == "Cleanup") ? f.display : f.decl->name;
    }
    int DeclareMethod(int sid, const FuncDecl& md, const ModScope& ms, const std::map<std::string, const Type*>* ifaceBind = nullptr) {
        StructInfo& si = P.structs[static_cast<std::size_t>(sid)];
        auto dup = si.methods.find(md.name);
        const bool special = md.name == "Init" || md.name == "Cleanup";  // the constructor or the destructor
        if (dup != si.methods.end())
            Fail("OS2004", md.line, md.col,
                 (special ? si.name + " already has a " + MemberWord(md.name) : "`" + md.name + "` is already defined in " + si.name) +
                     " (line " + std::to_string(P.funcs[static_cast<std::size_t>(dup->second)].decl->line) + ")" +
                     (md.name == "Init" ? ": one constructor per type (default values give it optional parameters)" : ""));
        for (const FieldDecl& fd : si.decl->fields)
            if (!special && fd.name == md.name)
                Fail("OS2004", md.line, md.col, "`" + md.name + "` is already a field of " + si.name + " (line " +
                                                    std::to_string(fd.line) + ")");
        if (si.isClass && md.thisMode == ParamMode::Own)
            Fail("OS2096", md.line, md.col, "a method of the class " + si.name + " cannot take `own this`: `this` is a "
                                            "reference to the object, which other references may share");
        for (const PropertyDecl& pd : si.decl->props)  // design note 75: one name for one member
            if (pd.name == md.name)
                Fail("OS2199", md.line, md.col, "`" + md.name + "` is already a property of " + si.name + " (line " +
                                                    std::to_string(pd.line) + ")");
        if (!md.propertyOf.empty()) {
            const PropertyDecl* pd = nullptr;
            for (const PropertyDecl& p : si.decl->props)
                if (p.name == md.propertyOf) pd = &p;
            for (const FieldDecl& fd : si.decl->fields)
                if (fd.name == md.propertyOf)
                    Fail("OS2199", pd ? pd->line : md.line, pd ? pd->col : md.col,
                         "`" + md.propertyOf + "` is already a field of " + si.name + " (line " + std::to_string(fd.line) +
                             "): a property reads or sets fields with other names");
            auto same = si.methods.find(md.propertyOf);
            if (same != si.methods.end())
                Fail("OS2199", pd ? pd->line : md.line, pd ? pd->col : md.col,
                     "`" + md.propertyOf + "` is already a method of " + si.name + " (line " +
                         std::to_string(P.funcs[static_cast<std::size_t>(same->second)].decl->line) + ")");
            if (pd && static_cast<int>(md.vis) > static_cast<int>(pd->vis))
                Fail("OS2192", md.declLine, md.declCol,
                     "an accessor can be less visible than its property, not more: `" + md.propertyOf + "` is " +
                         VisibilityWord(pd->vis) + ", so its `" + md.name.substr(0, 3) + "` cannot be " +
                         VisibilityWord(md.vis));
            propertyNames_.insert(md.propertyOf);
        }
        FuncInfo fi;
        fi.name = md.name;
        fi.display = si.name + "." + MemberWord(md.name);
        fi.module = ms.name;
        fi.file = ms.file;
        fi.decl = &md;
        fi.isUnsafe = md.isUnsafe;
        fi.methodOf = sid;
        fi.tbind = si.tbind;
        if (ifaceBind)  // a default body of a generic interface's instance: its T (the struct's own are out of its sight)
            for (const auto& b : *ifaceBind) fi.tbind[b.first] = b.second;
        fi.tbind["Self"] = si.type;  // `Self` in a method (also an interface's default body): this type (round E2)
        fi.lazy = (si.templ >= 0 || ifaceBind) && md.name != "Cleanup";
        fi.isGeneric = !md.typeParams.empty();  // round E6 (X10): a method with type parameters of its own is a template
        fi.symbol = UniqueSymbol(ms.name + "." + fi.display);
        int idx = static_cast<int>(P.funcs.size());
        si.methods[md.name] = idx;
        const bool generic = fi.isGeneric;
        P.funcs.push_back(std::move(fi));
        if (signaturesDone && !generic) InFile(ms.file, [&] { Signature(P.funcs[static_cast<std::size_t>(idx)]); });
        return idx;
    }
    // Instances of generics are named after their type arguments, which can repeat across modules (two `Vec2`s): a
    // symbol is made unique with a number.
    std::string UniqueSymbol(const std::string& want) {
        // "Pair<int, string_view>" is "Pair<int,string_view>" in the executable: symbols have no spaces. The space inside
        // a two-word type name becomes '_': "Max<unsigned char>" is "Max<unsigned_char>".
        std::string s;
        for (std::size_t i = 0; i < want.size(); ++i) {
            const char c = want[i];
            if (c != ' ') {
                s += c;
                continue;
            }
            std::size_t w = s.size();
            while (w > 0 && (std::isalnum(static_cast<unsigned char>(s[w - 1])) || s[w - 1] == '_')) --w;
            const std::string word = s.substr(w);
            if (word == "signed" || word == "unsigned") s += '_';
        }
        const std::string base = s;
        for (int n = 2; !symbols.insert(s).second; ++n) s = base + "#" + std::to_string(n);
        return s;
    }

    // Everything the checker keeps while it works on one function, so a module-level constant can be worked out in
    // the middle of another function's body without seeing its names.
    struct Context {
        FuncInfo* fn;
        ModScope* mod;
        std::vector<std::map<std::string, int>> scopes;
        Flow flow;
        int unsafeDepth;
        std::vector<ConstInfo> localConsts;
        std::vector<LoopCtx> loops;
        const std::map<std::string, const Type*>* bind;
        std::vector<TryCtx> tries;
        int deferDepth;
        std::vector<DeferUse> defers;
        std::vector<DeferSet> deferSets;
    };
    Context SaveContext() {
        return Context{fn, mod, scopes, flow, unsafeDepth, localConsts, loops, bind, tries, deferDepth_, defers_, deferSets_};
    }
    void RestoreContext(Context& c) {
        fn = c.fn;
        mod = c.mod;
        scopes = std::move(c.scopes);
        flow = std::move(c.flow);
        unsafeDepth = c.unsafeDepth;
        localConsts = std::move(c.localConsts);
        loops = std::move(c.loops);
        bind = c.bind;
        tries = std::move(c.tries);
        deferDepth_ = c.deferDepth;
        defers_ = std::move(c.defers);
        deferSets_ = std::move(c.deferSets);
    }
    void EnterModule(const std::string& module) {
        fn = nullptr;
        mod = &ScopeOf(module);
        scopes.clear();
        flow = Flow{};
        unsafeDepth = 0;
        localConsts.clear();
        loops.clear();
        tries.clear();
        bind = nullptr;
    }
    struct LambdaFrame {
        Context outside;  // the context the lambda is written in
        FuncInfo* lam = nullptr;
        std::vector<std::string> names;  // what it captures, in order (capVars holds the matching variables)
        bool owning = false;
        int task = 0;  // design note 71: a ThreadUse (a lambda okay.thread runs on other threads, or a Scope's lambda)
    };
    // The function whose body is being checked, outside any lambda in it.
    FuncInfo* Outermost() const { return frames.empty() ? fn : frames.front().outside.fn; }
    // An unknown `name` in a function that is a variable of the program's top-level code (design note 65): those are
    // locals of the generated `main`, so a function cannot see them (OS2112). In the top-level code itself (or a lambda
    // there) the name is simply not declared yet, which stays OS2001.
    void TopLevelVariable(const std::string& name, int line, int col) {
        if (!mod) return;
        const ModuleFile& file = *P.files[static_cast<std::size_t>(mod->file)];
        if (!file.generatedMain) return;
        const FuncInfo* outer = Outermost();
        if (outer && outer->decl && outer->decl->generated) return;
        for (const std::string& v : file.topVars)
            if (v == name)
                Fail("OS2112", line, col,
                     "`" + name + "` is a variable of the program's top-level code; a function cannot use it: pass it "
                     "as a parameter, or make it a `const`");
    }
    // ---- lambdas and the names they capture (section 29)
    // `name` is not a local of the lambda being checked: a local of the code around it becomes a capture, or -1.
    int CaptureNamed(const Expr& x) {  // (where the name is written: design note 71's OS2173 points there)
        capLine_ = x.line;
        capCol_ = x.col;
        return Capture(x.text);
    }
    int Capture(const std::string& name) {
        if (frames.empty() || !fn || fn != frames.back().lam) return -1;  // (a default value is checked outside)
        return CaptureAt(frames.size() - 1, name);
    }
    int CaptureAt(std::size_t k, const std::string& name) {
        LambdaFrame& fr = frames[k];
        for (std::size_t i = 0; i < fr.names.size(); ++i)
            if (fr.names[i] == name) return fr.lam->capVars[i];
        int ov = -1;
        for (auto it = fr.outside.scopes.rbegin(); it != fr.outside.scopes.rend() && ov == -1; ++it) {
            auto f = it->find(name);
            if (f != it->end()) ov = f->second;
        }
        if (ov <= -2 || !fr.outside.fn) return -1;  // a local constant: not captured (it is not a variable)
        const bool found = ov >= 0;  // a variable of the code the lambda is written in (not one captured through it)
        if (ov == -1) {
            if (k == 0) return -1;
            ov = CaptureAt(k - 1, name);  // the lambda around this one captures it first
            if (ov < 0) return -1;
        }
        VarInfo& outer = fr.outside.fn->vars[static_cast<std::size_t>(ov)];
        if (fr.task == kUseStart && k > 0 && found) ScopeLocalCheck(k, ov, name);
        if (!fr.owning) outer.addrTaken = true;  // borrowed: it must live in memory
        VarInfo v;
        v.name = name;
        v.type = outer.type;
        v.line = outer.line;
        v.isParam = outer.isParam;
        v.mode = outer.mode;
        v.readOnly = outer.readOnly || fr.owning || fr.task != 0;  // an owning lambda's copies are read only
        v.threadShared = outer.threadShared || fr.task != 0;  // design note 71: other threads read it at the same time
        v.ownCopy = fr.owning;
        v.borrowed = true;
        int idx = static_cast<int>(fr.lam->vars.size());
        fr.lam->vars.push_back(v);
        fr.lam->capVars.push_back(idx);
        fr.names.push_back(name);
        // the lambda's own scope and flow: the current ones for the innermost lambda, else the saved ones
        bool innermost = k + 1 == frames.size();
        auto& sc = innermost ? scopes : frames[k + 1].outside.scopes;
        Flow& fl = innermost ? flow : frames[k + 1].outside.flow;
        sc.front()[name] = idx;
        if (static_cast<std::size_t>(idx) >= fl.set.size()) fl.set.resize(static_cast<std::size_t>(idx) + 1, 0);
        fl.set[static_cast<std::size_t>(idx)] = 1;
        return idx;
    }
    static std::string CapturedNames(const Expr& e) {
        std::string out;
        for (std::size_t i = 0; i < e.kids.size(); ++i)
            out += (i ? (i + 1 == e.kids.size() ? " and " : ", ") : "") + ("`" + e.kids[i]->text + "`");
        return out;
    }
    // (T a, U b) => body: a function of its own (checked here, in a context of its own) and a value of a function type.
    const Type* LambdaExpr(Expr& e, const Type* want) {
        FuncDecl& d = *e.lambda;
        const Type* wf = want && want->kind == Type::Kind::Func ? want : nullptr;
        const std::vector<const Type*>* hint = wf ? nullptr : lambdaHint_;  // round E6: types from a generic's parameter
        lambdaHint_ = nullptr;
        if (hint && hint->size() != d.params.size())
            FailAt("OS2002", e, "expected a function of " + Plural(hint->size(), "parameter") + ", found a lambda with " +
                                    Plural(d.params.size(), "parameter"));
        if (wf && wf->fparams.size() != d.params.size())
            FailAt("OS2002", e, "expected " + wf->name + ", found a lambda with " + Plural(d.params.size(), "parameter"));
        FuncInfo* outer = Outermost();
        P.funcs.emplace_back();
        const int li = static_cast<int>(P.funcs.size() - 1);
        FuncInfo& L = P.funcs.back();
        L.name = "lambda";
        L.module = mod->name;
        L.file = outer ? outer->file : mod->file;
        L.decl = &d;
        L.ownDecl = e.lambda;
        L.display = (outer ? outer->display : std::string("?")) + ".lambda";
        L.symbol = UniqueSymbol((outer ? outer->symbol : mod->name) + ".lambda");
        L.isLambda = true;
        L.checked = true;  // checked here, not by the loop over functions
        if (outer) {
            L.tbind = outer->tbind;
            L.usedAt = outer->usedAt;
        }
        for (std::size_t i = 0; i < d.params.size(); ++i) {
            const Param& p = d.params[i];
            const Type* t = p.type ? Resolve(*p.type, *mod) : wf ? wf->fparams[i] : hint ? (*hint)[i] : nullptr;
            if (!t) Fail("OS2002", p.line, p.col, "the type of `" + p.name + "` is not known here: write it (`int " + p.name + "`)");
            if (wf && t != wf->fparams[i])
                Fail("OS2002", p.line, p.col, "expected " + wf->fparams[i]->name + " for `" + p.name + "`, found " + t->name);
            if (outer) CheckNewName(p.name, p.line, p.col);
            L.params.push_back(t);
            L.modes.push_back(ParamMode::Read);
            VarInfo v;
            v.name = p.name;
            v.type = t;
            v.isParam = true;
            v.line = p.line;
            v.borrowed = true;
            L.vars.push_back(v);
        }
        L.result = wf ? wf->fresult : nullptr;  // null: from its `return`s
        L.error = wf ? wf->ferror : nullptr;    // a lambda throws only where a throwing function type is wanted (note 50)
        e.owning = e.owning || e.ownArg;  // `own (..) => ..` as an argument: an owning lambda given away
        int task = 0;
        if (taskArg_ == &e) {  // design note 71: the lambda okay.thread runs on other threads (or a Scope's lambda)
            task = taskUse_;
            taskArg_ = nullptr;
            L.inferError = !wf && !e.owning;  // its error type is what its `throw`s say (the ..Throwing twin takes it)
        }
        frames.push_back(LambdaFrame{SaveContext(), &L, {}, e.owning, task});
        try {
            fn = &L;
            scopes.assign(1, {});
            flow = Flow{};
            flow.set.assign(L.vars.size(), 1);
            for (std::size_t i = 0; i < L.vars.size(); ++i) scopes[0][L.vars[i].name] = static_cast<int>(i);
            unsafeDepth = 0;
            localConsts.clear();
            loops.clear();
            tries.clear();  // a `try` in a lambda passes its error to the lambda's caller (if it throws) or its own block
            deferDepth_ = 0;  // round E8: a lambda's `return` leaves the lambda, not a `defer` around it
            defers_.clear();
            deferSets_.clear();
            const int failsBefore = failCount_;
            BlockStmts(*d.body);
            if (failCount_ != failsBefore) Poisoned();  // design note 117: the statement the lambda is in ends quietly
            if (!L.result) L.result = voidT;
            if (!flow.dead && L.result != voidT)
                Fail("OS2008", d.line, d.col, "this lambda can reach its end without returning a value");
            NoteWarnVars(L);
        } catch (...) {
            RestoreContext(frames.back().outside);
            frames.pop_back();
            throw;
        }
        LambdaFrame fr = std::move(frames.back());
        frames.pop_back();
        RestoreContext(fr.outside);
        e.callee = li;
        // what it captures, as the code around it sees them: set and not moved; an owning lambda moves them in
        for (const std::string& name : fr.names) {
            auto n = std::make_unique<Expr>(MakeNode(ExprKind::Name, e.line, e.col));
            n->text = name;
            Check(*n, nullptr);
            if (e.owning) Consume(*n, true);
            e.kids.push_back(std::move(n));
        }
        if (!fr.names.empty()) {
            L.envKind = e.owning ? 2 : 1;
            e.borrowing = !e.owning;
            int off = 8;
            for (int v : L.capVars) {
                const Type* t = L.vars[static_cast<std::size_t>(v)].type;
                if (e.owning) {
                    off = (off + t->align - 1) / t->align * t->align;
                    L.capOffsets.push_back(off);
                    off += t->size;
                } else {
                    L.capOffsets.push_back(off);
                    off += 8;
                }
            }
            L.envSize = (off + 7) / 8 * 8;
            if (e.owning) {
                const ModScope& mem = ScopeOf("okay.mem");
                P.memAlloc = mem.funcs.at("Alloc");
                P.memFree = mem.funcs.at("Free");
                P.funcs.emplace_back();
                FuncInfo& D = P.funcs.back();
                FuncInfo& Lr = P.funcs[static_cast<std::size_t>(li)];
                D.name = "lambda cleanup";
                D.module = Lr.module;
                D.file = Lr.file;
                D.decl = Lr.decl;
                D.display = Lr.display + " cleanup";
                D.symbol = UniqueSymbol(Lr.symbol + ".cleanup");
                D.result = voidT;
                D.closureOf = li;
                D.checked = true;
                Lr.dropFn = static_cast<int>(P.funcs.size() - 1);
            }
        }
        const FuncInfo& Ld = P.funcs[static_cast<std::size_t>(li)];
        return FuncOf(Ld.params, Ld.result, false, Ld.error);
    }
    // x.M(args) where x is an interface value (through its vtable), or a type parameter in a body checked against its
    // constraints (the method of the interface that has it).
    const Type* IfaceCall(Expr& e, const Type* bt) {
        Expr& callee = *e.kids[0];
        Expr& base = *callee.kids[0];
        const std::string& member = callee.text;
        const FuncInfo* g = nullptr;
        int index = -1;
        std::vector<int> ids = bt->kind == Type::Kind::Iface ? std::vector<int>{bt->ifaceId} : bt->bounds;
        for (int id : ids) {
            const IfaceInfo& ii = P.ifaces[static_cast<std::size_t>(id)];
            for (std::size_t k = 0; k < ii.methods.size(); ++k)
                if (ii.methods[k].name == member && !g) {
                    g = &ii.methods[k];
                    index = static_cast<int>(k);
                }
        }
        if (!g) {
            if (bt->kind == Type::Kind::Param)
                Fail("OS2010", callee.line, callee.col,
                     "`" + bt->name + "` has no method `" + member + "`: a type parameter has only the methods of the interfaces it is constrained by");
            Fail("OS2010", callee.line, callee.col, bt->name + " has no method `" + member + "`");
        }
        if (!e.argNames.empty()) NameArgs(e, ParamsOf(*g->decl), g->display, callee.line, callee.col);  // design note 75
        std::size_t nargs = e.kids.size() - 1;
        if (nargs != g->params.size() - 1)
            Fail("OS2005", callee.line, callee.col,
                 "`" + g->display + "` takes " + Plural(g->params.size() - 1, "argument") + ", got " + std::to_string(nargs));
        FuncInfo withSelf;  // round E2: on a type parameter, Self is that parameter
        if (selfT_) {
            bool uses = g->result == selfT_;
            for (std::size_t k = 1; k < g->params.size(); ++k) uses = uses || g->params[k] == selfT_;
            if (uses && bt->kind == Type::Kind::Iface) NotAsValue(bt, callee.line, callee.col);
            if (uses) {
                withSelf = *g;
                for (std::size_t k = 1; k < withSelf.params.size(); ++k)
                    if (withSelf.params[k] == selfT_) withSelf.params[k] = bt;
                if (withSelf.result == selfT_) withSelf.result = bt;
                g = &withSelf;
            }
        }
        if (g->modes[0] == ParamMode::Ref && !IsTemporary(base)) {
            int root = Changeable(base);
            if (root >= 0 && base.kind == ExprKind::Name) fn->vars[static_cast<std::size_t>(root)].addrTaken = true;
            ChangedPlace(base, root, base.line, base.col);
        }
        e.thisMode = static_cast<int>(g->modes[0]);
        Args(e, *g, 1, callee);
        ViewCallCheck(e, *g, 1, false);  // round E5: an implementation's body is not known here, so it may keep views
        Consume(base, false);
        e.builtin = kIfaceCall;
        e.made = bt;
        e.variant = index;
        return g->result;
    }
    // `x is Circle`: whether the interface value x holds a Circle; `if (x is Circle c)` also names it c (read only).
    const Type* IsType(Expr& e) {
        const Type* it = Check(*e.kids[0], nullptr);
        if (it->kind == Type::Kind::Enum && !e.pattern && e.type && e.type->kind == TypeRef::Kind::Named &&
            e.type->args.empty() && e.text.empty()) {
            // `x is None`, `t is Token.End`: the case of an enum value (round E1, X13)
            auto p = std::make_shared<Pattern>();
            p->kind = Pattern::Kind::Variant;
            p->name = e.type->name;
            p->line = e.type->line;
            p->col = e.type->col;
            e.pattern = std::move(p);
        }
        if (e.pattern) {
            e.kids[0]->prechecked = true;
            return IsPattern(e);
        }
        Consume(*e.kids[0], false);
        const Type* st = Resolve(*e.type, *mod);
        if (it->kind != Type::Kind::Iface) FailAt("OS2002", *e.kids[0], "`is` looks into an interface value, not " + A(it->name));
        if (!HasIface(st, it->ifaceId) || st->kind != Type::Kind::Struct)
            FailAt("OS2062", e, st->name + " does not implement " + it->name + ": " + A(it->name) + " never holds one");
        e.made = st;
        if (!e.text.empty()) {
            if (bindAt_ != &e)
                Fail("OS2002", e.fieldLines[0], e.fieldCols[0], "a name after `is` is only for `if (x is T name)`");
            bindAt_ = nullptr;
            CheckNewName(e.text, e.fieldLines[0], e.fieldCols[0]);
            int v = NewVar(e.text, st, e.fieldLines[0], true);
            fn->vars[static_cast<std::size_t>(v)].isRef = true;
            fn->vars[static_cast<std::size_t>(v)].borrowed = true;
            MarkSet(v);
            e.var = v;
        }
        return boolT;
    }
    // `x as Circle` where x is an interface value: a Circle? (okay.core's Optional): Has(a copy) when it holds one, else
    // None. Only for structs without cleanup (a copy of one with cleanup would own what the interface value owns).
    const Type* IfaceCast(Expr& e, const Type* to) {
        Expr& k = *e.kids[0];
        const Type* it = k.ty;
        if (to->kind != Type::Kind::Struct || !HasIface(to, it->ifaceId))
            FailAt("OS2062", e, to->name + " does not implement " + it->name + ": `as` on " + A(it->name) + " gives one of the structs that implement it");
        if (NeedsCleanup(to) && !to->isClass)  // a class reference is copied with its count (design note 38)
            FailAt("OS2065", e, "`as " + to->name + "` would copy a value that needs cleanup: write `if (x is " + to->name + " name)` to look at it");
        Consume(k, false);
        int opt = FindNamed("Optional", *mod, kFindEnum, e.line, e.col);
        if (opt < 0) Fail("OS2001", e.line, e.col, "okay.core has no Optional");
        e.made = to;
        const Type* r = InstEnum(opt, {to});
        LayoutEnum(r->enumId);
        return r;
    }
    // A function named as a value (section 29): {its code, no env}. Only a plain function of this program's own
    // convention, with read parameters, can be called through a value.
    const Type* FuncName(Expr& e, int fi, const Type* want = nullptr) {
        auto refuse = [&](const std::string& why) { FailAt("OS2011", e, "`" + e.text + "` cannot be used as a value: " + why); };
        if (P.funcs[static_cast<std::size_t>(fi)].isGeneric) {
            // design note 151: `Twice<long>` names one copy of a generic function, which is a value like any function
            const FuncInfo& tp = P.funcs[static_cast<std::size_t>(fi)];
            const std::vector<TypeParam>& tps = tp.decl->typeParams;
            for (const TypeParam& p : tps)
                for (const auto& c : p.constraints)
                    if (c && c->kind == TypeRef::Kind::Func)  // `F: (T) => R`: a copy per lambda (round E6, X12)
                        refuse("its type parameter `" + p.name + "` is a function type, made from the lambda a call gives "
                               "it; call it instead");
            std::vector<const Type*> targs;
            if (e.typeArgs.empty()) {
                // design note 156: `(long) => long f = Twice`, a parameter or a field of a function type: the type
                // arguments are worked out from that function type, its parameters and its result
                const bool fromWant = want && want->kind == Type::Kind::Func && want->fparams.size() == tp.decl->params.size();
                std::map<std::string, const Type*> got;
                if (fromWant) {
                    const ModScope& gms = ScopeOf(tp.module);
                    for (std::size_t i = 0; i < want->fparams.size(); ++i)
                        if (tp.decl->params[i].type) Unify(*tp.decl->params[i].type, want->fparams[i], tps, gms, got);
                    if (tp.decl->result && want->fresult && want->fresult != voidT) Unify(*tp.decl->result, want->fresult, tps, gms, got);
                }
                for (const TypeParam& p : tps) {
                    auto it = got.find(p.name);
                    if (it == got.end() || p.isConst)
                        refuse(std::string(fromWant ? "the function type it goes to does not say what `" + p.name + "` is"
                                                    : "it is generic, and a value names one copy of it") +
                               ": write its type arguments (`" + e.text + "<" + ParamList(tps) + ">`), or wrap a call in a lambda");
                    targs.push_back(it->second);
                }
            } else {
                if (!ArityFits(tps, e.typeArgs.size()))
                    FailAt("OS2056", e, "`" + tp.name + "` takes " + ArityText(tps) + " (" + tp.name + "<" + ParamList(tps) +
                                            ">), got " + std::to_string(e.typeArgs.size()));
                targs = TypeArgList(tps, e.typeArgs, *mod, ScopeOf(tp.module), tp.name);
            }
            InstanceDepthCheck(e, fi, targs);
            fi = InstFunc(fi, targs, Where(e));
        }
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(fi)];
        if (g.cAbi) {  // its address, a C function pointer (design note 41)
            if (g.decl && g.decl->variadic) refuse("it takes `...`; a C function pointer to one is not done yet");
            for (std::size_t i = 0; i < g.params.size(); ++i)
                if (!CPointerValue(g.params[i]))
                    refuse("its parameter " + g.params[i]->name + " cannot go through a C function pointer yet "
                           "(numbers, bools, pointers and C function pointers can)");
            if (g.result != voidT && !CPointerValue(g.result))
                refuse("its result " + g.result->name + " cannot come through a C function pointer yet");
            e.builtin = kCFuncName;
            e.callee = fi;
            return FuncOf(g.params, g.result, true);
        }
        if (g.isUnsafe) refuse("it is unsafe, and a call through a value is not marked `unsafe`");
        if (g.decl && g.decl->isAsync)  // design note 73
            FailAt("OS2207", e, "`" + e.text + "` is an async function: call it (the call gives its task), or wrap the call "
                                "in a lambda (`() => " + e.text + "(..)`)");
        if (g.refResult) refuse("it returns a `ref` place");
        for (ParamMode m : g.modes)
            if (m != ParamMode::Read) refuse("a function value's parameters are read only, and it has a `ref` or `own` parameter");
        e.builtin = kFuncName;
        e.callee = fi;
        P.funcs[static_cast<std::size_t>(fi)].used = true;
        return FuncOf(g.params, g.result, false, g.error);  // a throwing function is a throwing value (note 50)
    }
    // f(args) where f is a value of a function type (a variable, a parameter, a field, or a call's result): an
    // OkayScript function value, or a C function pointer (design note 41), whose call is unsafe as a call of an
    // `extern "C"` function is (the code is C's) and passes its arguments by value with the C convention.
    const Type* CallValue(Expr& e, const Type* ft) {
        if (!e.argNames.empty()) NoNames(e, "a function value (its type has no parameter names)");  // design note 75
        Expr& callee = *e.kids[0];
        const bool c = ft->kind == Type::Kind::CFunc;
        std::size_t nargs = e.kids.size() - 1;
        if (c && unsafeDepth == 0) FailAt("OS2009", callee, "a call through a C function pointer needs an `unsafe` block");
        if (nargs != ft->fparams.size())
            FailAt("OS2005", callee, "this " + ft->name + " takes " + Plural(ft->fparams.size(), "argument") + ", got " +
                                         std::to_string(nargs));
        Consume(callee, false);
        for (std::size_t i = 0; i < nargs; ++i) {
            Expr& arg = *e.kids[i + 1];
            if (arg.refArg || arg.ownArg)
                FailAt("OS2048", arg, c ? "a C function takes its arguments by value: leave `ref` and `own` out"
                                        : "a function value's parameters are read only: leave `ref` and `own` out");
            Require(arg, Check(arg, ft->fparams[i]), ft->fparams[i]);
            Consume(arg, false);
        }
        e.builtin = c ? kCallCValue : kCallValue;
        return ft->fresult;
    }
    // `name(args)` where name is a local, a captured variable or a module variable: its value must be a function.
    const Type* CallVariable(Expr& e) {
        Expr& callee = *e.kids[0];
        const Type* ft = Check(callee, nullptr);
        if (ft->kind != Type::Kind::Func && ft->kind != Type::Kind::CFunc)
            Fail("OS2002", callee.line, callee.col, "`" + callee.text + "` is a variable, not a function");
        const Type* r = CallValue(e, ft);
        if (fn && callee.kind == ExprKind::Name && callee.var >= 0)  // round E5: a borrowing lambda kept here may have
            for (int c : fn->vars[static_cast<std::size_t>(callee.var)].closureCaps)  // changed what it captures
                StaleViews(c, e.line, e.col);
        return r;
    }
    // A mistake inside an instance of a generic says which instance and where it was first used.
    template <class Fn>
    void InInstance(const FuncInfo& f, Fn run) {
        struct Mark {  // design note 117: a statement that fails inside says the same (StatementFailed)
            const FuncInfo*& at;
            const FuncInfo* was;
            ~Mark() { at = was; }
        } mark{instFn_, instFn_};
        instFn_ = &f;
        if (f.usedAt.empty()) {
            run();
            return;
        }
        try {
            run();
        } catch (CompileError& e) {
            if (!e.silent && std::string(e.what()).find(" (in ") == std::string::npos)
                throw WithMessage(e, std::string(e.what()) + " (in " + f.display + ", used at " + f.usedAt + ")");
            throw;
        }
    }

    // ---- values written in a declaration and used elsewhere (section 29): default argument values and field starting
    // values are checked where they are used, but in the module (and the generic instance) they were written in, with
    // no local names in sight, as a module-level constant is.
    const Type* CheckOutside(Expr& e, const Type* want, const std::string& module,
                             const std::map<std::string, const Type*>* tbind) {
        Context saved = SaveContext();
        const Type* t = nullptr;
        try {
            EnterModule(module);
            bind = tbind && !tbind->empty() ? tbind : nullptr;
            InFile(ScopeOf(module).file, [&] {
                t = Check(e, want);
                Require(e, t, want);
            });
        } catch (...) {
            RestoreContext(saved);
            throw;
        }
        RestoreContext(saved);
        return t;
    }
    // A new value of type t is made (`T()`, `T(args)`, an array without a value): the `$init` methods that set its
    // field starting values are compiled.
    void UseInits(const Type* t) {
        if (t->kind == Type::Kind::Struct) Layout(t->structId);
        if (!TypeHasInits(P, t)) return;
        if (t->kind == Type::Kind::Array) {
            UseInits(t->elem);
            return;
        }
        if (t->kind != Type::Kind::Struct) return;
        UseStructInits(P.structs[static_cast<std::size_t>(t->structId)]);
    }
    // A struct's (or class's) `$init` method is compiled, and those of its fields' types.
    void UseStructInits(const StructInfo& si) {
        auto m = si.methods.find("$init");
        if (m != si.methods.end()) P.funcs[static_cast<std::size_t>(m->second)].used = true;
        for (const FieldInfo& f : si.fields) UseInits(f.type);
    }
    // A module variable without a starting value whose type has field starting values: those, as bytes.
    void FlattenDefaults(const Type* t, int off, std::vector<InitItem>& out) {
        if (!TypeHasInits(P, t)) return;
        if (t->kind == Type::Kind::Array) {
            for (long long i = 0; i < t->count; ++i) FlattenDefaults(t->elem, off + static_cast<int>(i) * t->elem->size, out);
            return;
        }
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        for (std::size_t k = 0; k < si.fields.size(); ++k) {
            const FieldDecl& fd = si.decl->fields[k];
            if (!fd.init) {
                FlattenDefaults(si.fields[k].type, off + si.fields[k].offset, out);
                continue;
            }
            std::unique_ptr<Expr> v = CloneExpr(fd.init.get());
            CheckOutside(*v, si.fields[k].type, si.module, &si.tbind);
            Flatten(*v, si.fields[k].type, off + si.fields[k].offset, out);
        }
    }
    // The parameters of `g` from `first` on that take arguments: how many a call must give (those before the first
    // default value) and may give.
    static std::size_t RequiredArgs(const FuncInfo& g, std::size_t) {
        std::size_t n = 0;
        for (const Param& p : g.decl->params) {
            if (p.def) break;
            ++n;
        }
        return n;
    }
    static std::string ArgCount(const FuncInfo& g, std::size_t first) {
        std::size_t most = g.decl->params.size(), least = RequiredArgs(g, first);
        if (least == most) return Plural(most, "argument");
        return std::to_string(least) + " to " + std::to_string(most) + " arguments";
    }
    // A call that leaves out arguments whose parameters have default values gets copies of those values (checked by
    // Args in the function's own module).
    void FillDefaults(Expr& e, const FuncInfo& g, std::size_t first) {
        const std::size_t off = g.methodOf >= 0 ? 1 : 0;
        for (std::size_t i = first + (e.kids.size() - 1); i < g.params.size(); ++i) {
            if (i < off) return;
            const Param& p = g.decl->params[i - off];
            if (!p.def) return;  // the count check reports it
            std::unique_ptr<Expr> d = CloneExpr(p.def.get());
            d->defaultArg = true;
            e.kids.push_back(std::move(d));
        }
    }

    void EnsureConst(int idx) {
        ConstInfo& c = P.consts[static_cast<std::size_t>(idx)];
        if (c.state == 2) return;
        if (c.state == 3) Poisoned();  // it failed before (design note 117)
        if (c.state == 1)
            Fail("OS2020", c.decl->line, c.decl->col, "`" + c.name + "` is worked out from itself");
        c.state = 1;
        Context saved = SaveContext();
        try {
            EnterModule(c.module);
            InFile(c.file, [&] { ComputeConst(c, c.decl->type.get(), *const_cast<GlobalDecl*>(c.decl)->init); });
        } catch (...) {
            RestoreContext(saved);
            throw;
        }
        RestoreContext(saved);
        P.consts[static_cast<std::size_t>(idx)].state = 2;
    }

    // The type and value of `const [Type] name = init`: a whole number or a bool, known while compiling. Without a
    // type, a whole-number constant is like a literal: it takes the type where it is used.
    void ComputeConst(ConstInfo& c, const TypeRef* declType, Expr& init) {
        const Type* textT = declType ? Resolve(*declType, *mod) : nullptr;
        if ((textT && textT == strT) || (!declType && init.kind == ExprKind::Str)) {
            // design note 150: a text constant is a literal, or another text constant (which reads as its literal)
            Require(init, Check(init, strT), strT);
            if (init.kind != ExprKind::Str)
                FailAt("OS2020", init, "a text constant is a literal \"...\" or another text constant, known while "
                                       "compiling (a variable or a call is not)");
            c.type = strT;
            c.isText = true;
            c.text = init.text;
            return;
        }
        if (declType) {
            const Type* t = textT;
            if (!IsConstType(t))
                Fail("OS2002", declType->line, declType->col,
                     "a constant is a number, a bool, a char or a string_view, not " + t->name);
            Require(init, Check(init, t), t);
            c.type = t;
        } else if (IsLiteralConst(init)) {
            c.untyped = true;
            c.value = Eval(init, i64);
            c.type = i32;
            return;
        } else if (IsFloatLiteralConst(init)) {
            c.untyped = true;
            c.isFloat = true;
            c.fvalue = EvalFloat(init, f64T);
            c.value = init.value;
            c.type = f64T;
            return;
        } else {
            c.type = Check(init, nullptr);
            if (!IsConstType(c.type))
                FailAt("OS2002", init, "a constant is a number, a bool, a char or a string_view, not " + c.type->name);
        }
        // round E3 (X26): `const long K = Table(5)`, run while compiling; design note 152: any value made of calls,
        // constants and literals (`Table(5) + 1`, `math.Sqrt(2.0) / 2.0`)
        if (!init.isConst && CallsSomething(init) && !NotKnownEarly(init)) ConstFromCall(c, init);
        if (!init.isConst) FailAt("OS2020", init, "`" + c.name + "` needs a value known while compiling");
        c.value = init.value;
        c.fvalue = init.fvalue;
        c.isFloat = c.type->IsFloat();
    }
    // ---- `const assert(condition, "message")` (design note 116.4): the condition is worked out while compiling, as a
    // constant's value is (constants, SizeOf, and code run by the compile-time evaluator); false is OS2262 with the
    // message. In a generic checked against its constraints only (type arguments that are the parameters themselves)
    // the condition is type-checked and not worked out: each instance works out its own.
    const Expr* NotKnownEarly(const Expr& e) const {
        if (e.kind == ExprKind::Name && !e.isConst && (e.var >= 0 || e.global >= 0)) return &e;
        for (const auto& k : e.kids)
            if (k)
                if (const Expr* bad = NotKnownEarly(*k)) return bad;
        return nullptr;
    }
    void ConstAssert(Expr& cond, const std::string& message) {
        const Type* t = Check(cond, boolT);
        if (t != boolT) FailAt("OS2012", cond, "`const assert` needs a bool condition, found " + t->name);
        if (bind)
            for (const auto& b : *bind)
                if (b.second->kind == Type::Kind::Param) return;
        if (!cond.isConst) {
            if (const Expr* v = NotKnownEarly(cond))
                FailAt("OS2262", *v, "`const assert` is checked while compiling, and `" + v->text + "` is a variable: its "
                                     "value is only known when the program runs (use constants, or `if` and `panic`)");
            ConstInfo c;
            c.name = "the condition of `const assert`";
            c.file = fn ? fn->file : mod->file;
            ConstFromCall(c, cond);
        }
        if (cond.value == 0) {
            std::string where;
            if (fn && bind && !bind->empty()) where = " (in " + fn->display + ")";
            FailAt("OS2262", cond, "const assert failed" + (message.empty() ? std::string() : ": " + message) + where);
        }
    }
    // A constant whose value is a call of the program's functions: the call runs while compiling (CompileTime.cpp, the
    // interpreter of module variables' starting values, design note 57); the functions it reaches are checked first
    // (the loop over bodies may not have got to them).
    void ConstFromCall(ConstInfo& c, Expr& init) {
        auto ready = [&](int fi) {
            FuncInfo& f = P.funcs[static_cast<std::size_t>(fi)];
            if (f.checked || f.isGeneric || f.isExtern || !f.decl || !f.decl->body) return;
            f.checked = true;
            Context saved = SaveContext();
            try {
                InFile(f.file, [&] { InInstance(f, [&] { Body(f); }); });
            } catch (...) {
                RestoreContext(saved);
                throw;
            }
            RestoreContext(saved);
        };
        std::vector<unsigned char> bytes = RunAtCompileTime(
            P, init, c.file, [&](const Type* t, std::vector<InitItem>& items) { FlattenDefaults(t, 0, items); }, ready);
        const Type* t = init.ty;
        unsigned __int128 u = 0;
        for (std::size_t k = 0; k < bytes.size() && k < 16; ++k) u |= static_cast<unsigned __int128>(bytes[k]) << (8 * k);
        init.isConst = true;
        if (t->IsFloat()) {
            init.value = static_cast<i128>(u);
            if (t->size == 4) {
                float f;
                std::uint32_t w = static_cast<std::uint32_t>(u);
                std::memcpy(&f, &w, 4);
                init.fvalue = f;
            } else {
                double d;
                std::uint64_t w = static_cast<std::uint64_t>(u);
                std::memcpy(&d, &w, 8);
                init.fvalue = d;
            }
        } else {
            init.value = Wrap(static_cast<i128>(u), t);
        }
    }

    // A value of type t (a local, a parameter or a result) is on the stack: at most 1 MiB (design note 60).
    void StackFits(const Type* t, int line, int col, const std::string& what) {
        if (t && t->size > kMaxArrayBytes)
            Fail("OS2021", line, col,
                 what + " takes " + std::to_string(t->size) + " bytes, too many for the stack (the limit is 1 MiB): make "
                 "it a module variable or a List, or lend it with `ref`");
    }

    void EnsureGlobal(int idx) {
        GlobalInfo& g = P.globals[static_cast<std::size_t>(idx)];
        if (g.state == 2) return;
        if (g.state == 3) Poisoned();  // it failed before (design note 117)
        if (g.state == 1) Fail("OS2020", g.decl->line, g.decl->col, "`" + g.name + "` is worked out from itself");
        g.state = 1;
        Context saved = SaveContext();
        try {
            EnterModule(g.module);
            InFile(g.file, [&] {
                GlobalDecl& d = *const_cast<GlobalDecl*>(g.decl);
                const Type* t = nullptr;
                if (d.type) {
                    t = Resolve(*d.type, *mod);
                    if (ContainsSlice(t))
                        Fail("OS2011", d.type->line, d.type->col,
                             "a variable of the module cannot be a slice yet (stage 5: borrows)");
                    if (d.init && !d.shownName.empty()) {   // a constant array inside a function (design note 155)
                        try {
                            Require(*d.init, Check(*d.init, t), t);
                        } catch (const CompileError& e) {
                            if (e.code != "OS2001" || e.silent) throw;
                            Fail("OS2020", e.line, e.col, "`" + d.shownName + "` needs a value known while compiling: "
                                                          "constants, literals and calls, not a variable of the function (" +
                                                          std::string(e.what()) + ")");
                        }
                    } else if (d.init) {
                        Require(*d.init, Check(*d.init, t), t);
                    }
                } else {
                    t = Check(*d.init, nullptr);
                    if (t == voidT) FailAt("OS2002", *d.init, "expected a value, found void");
                }
                g.type = t;
                if (d.constArray && (t->kind != Type::Kind::Array || t->simd))
                    Fail("OS2002", g.decl->line, g.decl->col, "a constant array has an array type `T[N]`, found " + t->name);
                if (d.constArray && t->size > kMaxArrayBytes)
                    Fail("OS2021", g.decl->line, g.decl->col, "a constant array is at most 1 MiB (`" + g.name + "` takes " +
                                                                  std::to_string(t->size) + " bytes)");
                if (t->size > kMaxArrayBytes) {  // design note 60: in memory mapped when the program starts
                    auto refuse = [&](const std::string& why) {
                        Fail("OS2021", g.decl->line, g.decl->col,
                             "`" + g.name + "` takes " + std::to_string(t->size) + " bytes: " + why);
                    };
                    if (d.isThreadLocal) refuse("a threadlocal variable is at most 1 MiB (each thread has its own copy)");
                    if (P.objectMode)
                        refuse("a module variable over 1 MiB is not done yet in an object for a C or C++ program "
                               "(--emit obj): it is mapped by the program's own start");
                    if (d.init) refuse("a module variable over 1 MiB starts as zeros: give it no starting value");
                    if (NeedsCleanup(t)) refuse("a module variable over 1 MiB cannot hold values that need cleanup");
                    g.mapped = true;
                    P.usesMappedGlobals = true;
                }
                if (d.isThreadLocal && NeedsCleanup(t))
                    Fail("OS2085", g.decl->line, g.decl->col,
                         "a threadlocal variable cannot hold " + A(t->name) + ": it needs cleanup, and nothing cleans up a "
                         "thread's variables when the thread ends (keep it in the thread's function)");
                if (NeedsCleanup(t)) {
                    // A reference to a class object, `T?`, may be a module variable (design note 38.7): it starts as
                    // None and ends when main ends (Lower's ModuleCleanup). An object reached through it is pinned
                    // while a statement uses it, as through any place that is not a local. Other values that need
                    // cleanup stay refused: a List's buffer, say, could be replaced while a foreach walks it.
                    const bool optClass = OptionalClass(t, g.decl->line, g.decl->col);
                    if (t->isClass)
                        Fail("OS2060", g.decl->line, g.decl->col,
                             "a module variable of class " + t->name + " starts empty: write `" + t->name + "?` (None "
                             "until the program sets it)");
                    if (!optClass || P.objectMode)
                        Fail("OS2060", g.decl->line, g.decl->col,
                             "a module variable cannot hold " + A(t->name) + ": it needs cleanup, and only a reference to "
                             "a class object (`T?`) can be a module variable" +
                                 std::string(P.objectMode ? " in a program (an object for C or C++ has no main to end it)"
                                                          : " (keep this in a function and lend it with `ref`)"));
                    P.cleanupGlobals.push_back(idx);
                }
                curGlobal_ = idx;
                if (d.init) Flatten(*d.init, t, 0, g.init);
                else FlattenDefaults(t, 0, g.init);
            });
        } catch (...) {
            RestoreContext(saved);
            throw;
        }
        RestoreContext(saved);
        P.globals[static_cast<std::size_t>(idx)].state = 2;
    }

    // Calls in module variables' starting values (design note 57), run once every body is checked.
    struct Computed {
        int global = -1;
        int offset = 0;
        const Expr* call = nullptr;
    };
    std::vector<Computed> computed_;
    int curGlobal_ = -1;
    void RunCompileTimeCalls() {
        for (const Computed& c : computed_) {
            GlobalInfo& g = P.globals[static_cast<std::size_t>(c.global)];
            Context saved = SaveContext();
            EnterModule(g.module);
            std::vector<unsigned char> bytes;
            try {
                bytes = RunAtCompileTime(
                    P, *c.call, g.file, [&](const Type* t, std::vector<InitItem>& items) { FlattenDefaults(t, 0, items); },
                    [](int) {});  // every body is checked by now
            } catch (...) {
                RestoreContext(saved);
                throw;
            }
            RestoreContext(saved);
            for (std::size_t k = 0; k < bytes.size(); k += 8) {
                const int n = static_cast<int>(std::min<std::size_t>(8, bytes.size() - k));
                unsigned __int128 v = 0;
                for (int b = 0; b < n; ++b) v |= static_cast<unsigned __int128>(bytes[k + static_cast<std::size_t>(b)]) << (8 * b);
                if (!v) continue;
                InitItem it;
                it.offset = c.offset + static_cast<int>(k);
                it.size = n;
                it.value = static_cast<__int128>(v);
                g.init.push_back(it);
            }
        }
    }

    // A module variable's starting value as bytes: numbers, bools, strs, and structs and arrays of them.
    void Flatten(Expr& e, const Type* t, int off, std::vector<InitItem>& out) {
        if (e.kind == ExprKind::Call && !e.isConst && e.builtin == 0 && e.callee >= 0) {
            // A call (design note 57): run after every body is checked (RunCompileTimeCalls), its bytes put here.
            computed_.push_back(Computed{curGlobal_, off, &e});
            P.funcs[static_cast<std::size_t>(e.callee)].used = true;
            return;
        }
        if (t->IsInt() || t == boolT || t->IsFloat() || t->IsChar()) {
            if (!e.isConst) FailAt("OS2020", e, "a module variable starts with a value known while compiling");
            out.push_back(InitItem{off, t->size, e.value, false, ""});
            return;
        }
        if (t == strT && e.kind == ExprKind::Str) {
            out.push_back(InitItem{off, 16, 0, true, e.text});
            return;
        }
        if (t->kind == Type::Kind::CFunc && e.builtin == kCFuncName) {  // a C function's address (design note 41)
            InitItem it{off, 8, 0, false, ""};
            it.code = P.funcs[static_cast<std::size_t>(e.callee)].symbol;
            out.push_back(it);
            return;
        }
        if (t->kind == Type::Kind::Struct && e.kind == ExprKind::StructLit) {
            const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
            for (std::size_t i = 0; i < e.kids.size(); ++i)
                for (const FieldInfo& f : si.fields)
                    if (f.name == e.fieldNames[i]) Flatten(*e.kids[i], f.type, off + f.offset, out);
            return;
        }
        if (t->kind == Type::Kind::Array && e.kind == ExprKind::ArrayLit) {
            for (std::size_t i = 0; i < e.kids.size(); ++i)
                Flatten(*e.kids[i], t->elem, off + static_cast<int>(i) * t->elem->size, out);
            return;
        }
        if (t->simd && e.builtin == kVecMake && e.made == t) {  // T(), T(x), T(l0, ..): constant lanes (design note 61)
            const std::size_t n = e.kids.size() - 1;
            for (long long i = 0; i < t->count && n > 0; ++i)
                Flatten(*e.kids[n == 1 ? 1 : static_cast<std::size_t>(i) + 1], t->elem,
                        off + static_cast<int>(i) * t->elem->size, out);
            return;  // T(): zeros, as everything not listed
        }
        FailAt("OS2020", e, "a module variable starts with a value known while compiling: a number, a bool, a string_view, a C function, a vector made of constants, or a struct or array of them");
    }

    // ---- names of other modules (`lib.add`, `lib.Point`, `lib.LIMIT`): an import's name, a dot, and a public name
    bool IsModuleAlias(const Expr& base) const {
        return base.kind == ExprKind::Name && IsImportAlias(base.text) && mod->imports.at(base.text) != kArchModule;
    }
    static void NeedPublic(bool isPublic, const std::string& name, const ModScope& owner, int line, int col) {
        if (!isPublic)
            Fail("OS2030", line, col,
                 "`" + name + "` is private to module `" + owner.name + "`: add `public` to use it from another module");
    }
    // The constant `alias.name` names, or null when it is not one.
    const ConstInfo* QualConst(const Expr& e, bool checkPublic) {
        if (e.kind != ExprKind::Field || e.kids.empty() || !IsModuleAlias(*e.kids[0])) return nullptr;
        ModScope& t = ScopeOf(mod->imports.at(e.kids[0]->text));
        auto it = t.consts.find(e.text);
        if (it == t.consts.end()) return nullptr;
        if (checkPublic) NeedPublic(P.consts[static_cast<std::size_t>(it->second)].decl->isPublic, e.text, t, e.line, e.col);
        EnsureConst(it->second);
        return &P.consts[static_cast<std::size_t>(it->second)];
    }
    // `alias.name` as a value: a constant or a variable of the module `alias` names. The node becomes a Name that is
    // looked up there (e.qual).
    void ResolveQualified(Expr& e) {
        const std::string alias = e.kids[0]->text;
        const std::string path = mod->imports.at(alias);
        ModScope& t = ScopeOf(path);
        const std::string& n = e.text;
        auto c = t.consts.find(n);
        auto g = t.globals.find(n);
        if (c != t.consts.end()) {
            NeedPublic(P.consts[static_cast<std::size_t>(c->second)].decl->isPublic, n, t, e.line, e.col);
        } else if (g != t.globals.end()) {
            NeedPublic(P.globals[static_cast<std::size_t>(g->second)].decl->isPublic, n, t, e.line, e.col);
        } else if (t.funcs.count(n)) {  // `alias.F` as a function value (design note 151); QualifiedName names it
            NeedPublic(P.funcs[static_cast<std::size_t>(t.funcs.at(n))].decl->isPublic, n, t, e.line, e.col);
        } else if (t.structs.count(n)) {
            Fail("OS2001", e.line, e.col, "`" + alias + "." + n + "` is a type, not a value");
        } else {
            if (path == "okay.math") OldMathName(n, e.line, e.col);
            FailMeant("OS2001", e.line, e.col, "`" + alias + "." + n + "` is not in " + path, n, ModuleNames(t));
        }
        e.kind = ExprKind::Name;
        e.qual = t.name;
        e.kids.clear();
    }
    const Type* QualifiedName(Expr& e) {
        ModScope& t = ScopeOf(e.qual);
        auto c = t.consts.find(e.text);
        if (c != t.consts.end()) {
            EnsureConst(c->second);
            const ConstInfo& ci = P.consts[static_cast<std::size_t>(c->second)];
            if (ci.isText) return TextConstUse(e, ci);
            e.isConst = true;
            e.value = ci.value;
            e.fvalue = ci.fvalue;
            return ci.type;
        }
        auto g = t.globals.find(e.text);
        if (g == t.globals.end()) {  // a function of that module (ResolveQualified checked it is one, and public)
            auto f = t.funcs.find(e.text);
            if (f != t.funcs.end()) return FuncName(e, f->second);
        }
        EnsureGlobal(g->second);
        e.global = g->second;
        return P.globals[static_cast<std::size_t>(g->second)].type;
    }
    // What a (maybe qualified) name of a struct (which 0), an enum (1) or a function (2) stands for: its index, or
    // -1. An unqualified name not in the module is looked up in the prelude last: okay.core and the library modules it
    // imports (their public names are usable everywhere, as `print` is).
    enum { kFindStruct = 0, kFindEnum = 1, kFindFunc = 2, kFindIface = 3 };
    static const std::map<std::string, int>& Names(const ModScope& m, int which) {
        return which == kFindStruct ? m.structs : which == kFindEnum ? m.enums : which == kFindIface ? m.ifaces : m.funcs;
    }
    bool IsPublicItem(int which, int idx) const {
        if (which == kFindStruct) return P.structs[static_cast<std::size_t>(idx)].decl->isPublic;
        if (which == kFindEnum) return P.enums[static_cast<std::size_t>(idx)].decl->isPublic;
        if (which == kFindIface) return P.ifaces[static_cast<std::size_t>(idx)].decl->isPublic;
        return P.funcs[static_cast<std::size_t>(idx)].decl->isPublic;
    }
    std::vector<const ModScope*> PreludeScopes() {
        std::vector<const ModScope*> out;
        if (mods.size() < 2) return out;
        out.push_back(&mods[1]);
        for (const auto& im : mods[1].imports)
            if (im.second != kArchModule) out.push_back(&ScopeOf(im.second));
        return out;
    }
    // ---- type aliases (design note 116.3): `type Name = Existing`, `type Many<T> = List<T>`. An alias is the type it
    // names (the same Type object), worked out the first time it is needed, in its own module's scope.
    struct AliasInfo {
        const AliasDecl* decl = nullptr;
        std::string module;
        int state = 0;               // not generic: 0 not worked out, 1 being worked out, 2 done
        const Type* type = nullptr;  // not generic: the type, once done
    };
    std::vector<AliasInfo> aliasInfos_;
    std::vector<int> aliasStack_;    // the aliases being worked out, outermost first (a cycle's message, its limit)
    void DeclareAliases(ModScope& ms, const ModuleFile& file) {
        static const char* const builtIn[] = {"int", "long", "short", "char", "bool", "float", "double", "string_view",
                                              "void", "signed", "unsigned", "Self", "dynamic"};
        for (const AliasDecl& d : file.aliases) {
            for (const char* b : builtIn)
                if (d.name == b)
                    Fail("OS2261", d.line, d.col, "`" + d.name + "` is a type of the language: give the alias another name");
            int prev = 0;
            if (ms.structs.count(d.name)) prev = P.structs[static_cast<std::size_t>(ms.structs[d.name])].decl->line;
            if (ms.enums.count(d.name)) prev = P.enums[static_cast<std::size_t>(ms.enums[d.name])].decl->line;
            if (ms.ifaces.count(d.name)) prev = P.ifaces[static_cast<std::size_t>(ms.ifaces[d.name])].decl->line;
            if (ms.aliases.count(d.name)) prev = aliasInfos_[static_cast<std::size_t>(ms.aliases[d.name])].decl->line;
            if (prev) Fail("OS2004", d.line, d.col, "`" + d.name + "` is already defined (line " + std::to_string(prev) + ")");
            ms.aliases[d.name] = static_cast<int>(aliasInfos_.size());
            AliasInfo ai;
            ai.decl = &d;
            ai.module = ms.name;
            aliasInfos_.push_back(ai);
        }
    }
    // The alias a (maybe qualified) type name stands for where module `ms` writes it: the module's own, a public one
    // of an imported module (`alias.Name`), or a public one of the prelude. -1: not an alias.
    int FindAlias(const std::string& name, const ModScope& ms, int line, int col) {
        if (aliasInfos_.empty()) return -1;
        const std::size_t dot = name.rfind('.');
        if (dot != std::string::npos) {
            auto imp = ms.imports.find(name.substr(0, dot));
            if (imp == ms.imports.end() || imp->second == kArchModule) return -1;
            const ModScope& owner = ScopeOf(imp->second);
            auto a = owner.aliases.find(name.substr(dot + 1));
            if (a == owner.aliases.end()) return -1;
            if (&owner != &ms)
                NeedPublic(aliasInfos_[static_cast<std::size_t>(a->second)].decl->isPublic, name.substr(dot + 1), owner, line, col);
            return a->second;
        }
        auto own = ms.aliases.find(name);
        if (own != ms.aliases.end()) return own->second;
        if (ms.structs.count(name) || ms.enums.count(name) || ms.ifaces.count(name)) return -1;  // the module's own hide the prelude's
        for (const ModScope* pre : PreludeScopes()) {
            if (pre == &ms) continue;
            auto f = pre->aliases.find(name);
            if (f != pre->aliases.end() && aliasInfos_[static_cast<std::size_t>(f->second)].decl->isPublic) return f->second;
        }
        return -1;
    }
    // The type alias `ai` names, with `args` for its type parameters. An alias that names itself, straight or through
    // others, is OS2261 (a generic one that grows each time is stopped at 32 levels).
    const Type* AliasOf(int ai, const std::vector<const Type*>& args, int line, int col) {
        AliasInfo& info = aliasInfos_[static_cast<std::size_t>(ai)];
        const AliasDecl& d = *info.decl;
        const bool generic = !d.typeParams.empty();
        if (!generic && info.state == 2) return info.type;
        if ((!generic && info.state == 1) || aliasStack_.size() > 32) {
            std::string chain;
            std::size_t from = 0;
            for (std::size_t i = 0; i < aliasStack_.size(); ++i)
                if (aliasStack_[i] == ai) { from = i; break; }
            for (std::size_t i = from; i < aliasStack_.size() && i < from + 4; ++i)
                chain += aliasInfos_[static_cast<std::size_t>(aliasStack_[i])].decl->name + " -> ";
            if (aliasStack_.size() > from + 4) chain += "... -> ";
            Fail("OS2261", line, col,
                 "the type alias `" + d.name + "` names itself (" + chain + d.name + "): an alias is another name for a "
                 "type that exists without it");
        }
        std::map<std::string, const Type*> tb;
        for (std::size_t i = 0; i < d.typeParams.size(); ++i) tb[d.typeParams[i].name] = args[i];
        const auto* savedBind = bind;
        const std::size_t depth = aliasStack_.size();
        info.state = generic ? 0 : 1;
        aliasStack_.push_back(ai);
        const Type* t = nullptr;
        try {
            bind = generic ? &tb : nullptr;
            const ModScope& own = ScopeOf(info.module);
            InFile(own.file, [&] { t = Resolve(*d.target, own); });
        } catch (...) {
            bind = savedBind;
            aliasStack_.resize(depth);
            info.state = 0;
            throw;
        }
        bind = savedBind;
        aliasStack_.resize(depth);
        if (!generic) {
            info.state = 2;
            info.type = t;
        }
        return t;
    }
    // The struct, enum or interface an alias without type parameters names, as FindNamed gives them (`Point { .. }`,
    // `Shade.Green`, `Scores()` through an alias); -1 when the name is no such alias.
    int AliasNamed(const std::string& name, const ModScope& ms, int which, int line, int col) {
        if (which != kFindStruct && which != kFindEnum && which != kFindIface) return -1;
        const int ai = FindAlias(name, ms, line, col);
        if (ai < 0 || !aliasInfos_[static_cast<std::size_t>(ai)].decl->typeParams.empty()) return -1;
        const Type* t = AliasOf(ai, {}, line, col);
        if (which == kFindStruct && t->kind == Type::Kind::Struct) return t->structId;
        if (which == kFindEnum && t->kind == Type::Kind::Enum) return t->enumId;
        if (which == kFindIface && t->kind == Type::Kind::Iface) return t->ifaceId;
        return -1;
    }
    int FindNamed(const std::string& name, const ModScope& ms, int which, int line, int col) {
        if (!aliasInfos_.empty())
            if (int a = AliasNamed(name, ms, which, line, col); a >= 0) return a;
        std::size_t dot = name.rfind('.');
        const ModScope* owner = &ms;
        std::string plain = name;
        if (dot != std::string::npos) {
            auto imp = ms.imports.find(name.substr(0, dot));
            if (imp == ms.imports.end() || imp->second == kArchModule) return -1;
            owner = &ScopeOf(imp->second);
            plain = name.substr(dot + 1);
        }
        const auto& names = Names(*owner, which);
        auto s = names.find(plain);
        if (s != names.end()) {
            if (owner != &ms) NeedPublic(IsPublicItem(which, s->second), plain, *owner, line, col);
            return s->second;
        }
        if (dot != std::string::npos) return -1;
        for (const ModScope* pre : PreludeScopes()) {
            if (pre == &ms) continue;
            const auto& pn = Names(*pre, which);
            auto f = pn.find(plain);
            if (f != pn.end() && IsPublicItem(which, f->second)) return f->second;
        }
        return -1;
    }
    // The struct a (maybe qualified) type name stands for, or null.
    const StructInfo* FindStruct(const std::string& name, const ModScope& ms, int line, int col) {
        int i = FindNamed(name, ms, kFindStruct, line, col);
        return i < 0 ? nullptr : &P.structs[static_cast<std::size_t>(i)];
    }
    EnumInfo* FindEnum(const std::string& name, const ModScope& ms, int line, int col) {
        int i = FindNamed(name, ms, kFindEnum, line, col);
        return i < 0 ? nullptr : &P.enums[static_cast<std::size_t>(i)];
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
        if (si.state == 3) Poisoned();  // its layout failed before (design note 117)
        if (si.state == 1 && si.isClass) return;  // a reference to an object being laid out: its size is a word (section 38)
        if (si.state == 1) Fail("OS2018", si.decl->line, si.decl->col, "struct " + si.name + " contains itself");
        si.state = 1;
        const ModScope& ms = ScopeOf(si.module);
        const auto* savedBind = bind;
        bind = si.tbind.empty() ? nullptr : &si.tbind;
        struct Restore {
            const std::map<std::string, const Type*>*& b;
            const std::map<std::string, const Type*>* v;
            ~Restore() { b = v; }
        } restore{bind, savedBind};
        // a class's fields come after the object header (design note 38): the strong count, the weak count, the busy word
        int offset = si.isClass ? kObjectHeader : 0;
        int align = si.isClass ? 8 : 1;
        // `@packed`: no padding, alignment 1; `@align(n)`: alignment at least n (round E3, design note 67)
        for (const auto& a : si.decl->attrs)
            if (a->resolved == -1) ResolveAttribute(*a, ScopeOf(si.module), !si.isClass);
        const bool packed = FindAttr(si.decl->attrs, kAttrPacked) != nullptr;
        const Attribute* alignAttr = FindAttr(si.decl->attrs, kAttrAlign);
        const Attribute* cLayout = FindAttr(si.decl->attrs, kAttrCLayout);  // design note 122
        if (cLayout) CLayoutStruct(si, *cLayout, packed);
        std::set<std::string> names;
        for (const FieldDecl& fd : si.decl->fields) {
            if (!names.insert(fd.name).second)
                Fail("OS2004", fd.line, fd.col, "field `" + fd.name + "` is already defined in " + si.name);
            const Type* ft = Resolve(*fd.type, ms);
            if (fd.isWeak) {
                if (!ft->isClass)
                    Fail("OS2096", fd.line, fd.col, "`weak` goes with a reference to a class, not " + A(ft->name) +
                                                        " (a weak reference reads as `" + ft->name + "?` once the object is gone)");
                if (fd.init)
                    FailAt("OS2096", *fd.init, "a `weak` field has no starting value: it starts empty (reading it gives none)");
                StructInfo& target = P.structs[static_cast<std::size_t>(ft->structId)];
                target.weakUsed = true;
                ft = WeakOf(ft);
            }
            if (si.module != "okay.sync") GuardStays(ft, "a field of " + si.name, fd.line, fd.col);
            if (ContainsSlice(ft) && si.isClass)  // round E6 (X22): a struct may hold a slice (the view rule follows it)
                Fail("OS2161", fd.line, fd.col, "a class object cannot hold a slice: it may outlive the items the slice looks "
                                                "into (a struct can; or keep a List)");
            if (si.isShareable) {
                // every field of a shareable class is reached by several threads at once (design note 38)
                std::string why;
                const Type* seen = ft->kind == Type::Kind::Weak ? ft->elem : ft;
                if (!ThreadSafe(seen, why, true))
                    Fail("OS2097", fd.line, fd.col, "a field of the shareable class " + si.name + " must be safe to use from "
                                                        "several threads at once, and " + seen->name + " is not: " + why);
            }
            if (ft->kind == Type::Kind::Struct && !ft->isClass) Layout(ft->structId);
            if (ft->kind == Type::Kind::Enum) LayoutEnum(ft->enumId);
            if (cLayout) {
                std::string why;
                if (!HasCType(ft, why))
                    Fail("OS2130", fd.line, fd.col, "`" + fd.name + "` of the @c_layout struct " + si.name + " cannot be " +
                                                        A(ft->name) + ": " + why);
            }
            if (packed && ft->kind == Type::Kind::Struct && P.structs[static_cast<std::size_t>(ft->structId)].module == "okay.sync")
                Fail("OS2130", fd.line, fd.col, "a field of the @packed struct " + si.name + " cannot be " + A(ft->name) +
                                                    ": what threads share must stay aligned (atomic operations need it)");
            if (!packed && offset % ft->align) offset += ft->align - offset % ft->align;
            si.fields.push_back(FieldInfo{fd.name, ft, offset});
            if (static_cast<long long>(offset) + ft->size > kMaxTypeBytes)
                Fail("OS2021", fd.line, fd.col, "`" + si.name + "` would take more than 1 GiB with `" + fd.name + "`");
            offset += ft->size;
            if (ft->align > align && !packed) align = ft->align;
        }
        if (alignAttr && alignAttr->values[0] > align) align = static_cast<int>(alignAttr->values[0]);
        if (offset % align) offset += align - offset % align;
        if (si.isClass) {  // the value is the reference; the object is on the heap
            si.objSize = offset;
            si.objAlign = align;
            ClassDrop(id);
        } else {
            si.type->size = offset;
            si.type->align = align;
        }
        si.state = 2;
    }

    // ---- `@c_layout` (design note 122, design note 6.7). The compiler lays every struct out as C does already (fields
    // in the order written, each at the next offset its alignment allows, the size a multiple of the largest
    // alignment: the System V and Windows x64 rule); the attribute is the checked promise that it stays so and that
    // each field is something C has: so a struct can be handed to C and read there field by field.
    void CLayoutStruct(const StructInfo& si, const Attribute& a, bool packed) {
        if (packed)
            Fail("OS2130", a.line, a.col, "`@c_layout` and `@packed` do not go together: C has no packed structs (only "
                                          "compilers' own extensions do); leave one out");
        if (si.decl->fields.empty())
            Fail("OS2130", a.line, a.col, "the @c_layout struct " + si.name + " has no fields, and C has no empty struct");
        for (const FuncDecl& m : si.decl->methods)
            if (m.name == "Cleanup")
                Fail("OS2130", m.line, m.col, "a @c_layout struct has no destructor: C copies and drops its bytes without "
                                              "calling one (clean up in a function of your own)");
    }
    // Whether a field of type t has a C type of the same layout; `why` says why not.
    bool HasCType(const Type* t, std::string& why) const {
        switch (t->kind) {
        case Type::Kind::Int: case Type::Kind::Float: case Type::Kind::Bool: case Type::Kind::Char:
        case Type::Kind::Ptr: case Type::Kind::CFunc:
            return true;  // char is a 32-bit code point (C's uint32_t); ptr<T> and C function pointers are addresses
        case Type::Kind::Enum:
            if (!t->payload) return true;  // a plain enum is its number type
            why = "an enum with data (or a `T?`) is a tag and the data of one case, which C has no one type for; a "
                  "plain enum is its number type";
            return false;
        case Type::Kind::Array:
            if (t->simd) {
                why = "a SIMD vector has no type in C itself (only compilers' own extensions); use an array of 4 floats";
                return false;
            }
            return HasCType(t->elem, why);
        case Type::Kind::Str:
            why = "a string_view is a pointer and a length, two values C has no one type for; use ptr<unsigned char> and "
                  "a length";
            return false;
        case Type::Kind::Slice:
            why = "a slice is a pointer and a count, two values C has no one type for; use ptr<T> and a count";
            return false;
        case Type::Kind::Func:
            why = "a function value is a code address and the names it captured; use a C function pointer, "
                  "`extern \"C\" (T) => R`";
            return false;
        case Type::Kind::Iface:
            why = "an interface value is a pointer and a table of methods, which C does not have";
            return false;
        case Type::Kind::Weak:
            why = "a weak reference is to a class object, which C does not have";
            return false;
        case Type::Kind::Struct: {
            if (t->isClass) {
                why = "a class is a counted reference to an object on the heap, which C does not count; keep a ptr<T> "
                      "to C's data, or a @c_layout struct";
                return false;
            }
            const StructInfo& in = P.structs[static_cast<std::size_t>(t->structId)];
            if (FindAttr(in.decl->attrs, kAttrCLayout)) return true;
            if (in.module.compare(0, 5, "okay.") == 0) {
                why = in.name == "string" ? "a string owns its bytes on the heap; keep ptr<unsigned char> and a length"
                                          : "it is a standard library type, which C does not have";
                return false;
            }
            why = "a struct inside a @c_layout struct is @c_layout too: write @c_layout before `" + in.name + "`";
            return false;
        }
        default:
            why = "it has no C type";
            return false;
        }
    }

    // An enum: a plain one is a number of its tag type (int unless `enum E : unsigned char`), its cases 0, 1, 2... or the values
    // written; one with data is the tag, then (at the largest alignment of any case's data) the case's fields, sized
    // for the largest case.
    void LayoutEnum(int id) {
        EnumInfo& en = P.enums[static_cast<std::size_t>(id)];
        if (en.state == 2) return;
        if (en.state == 3) Poisoned();  // its layout failed before (design note 117)
        if (en.state == 1) Fail("OS2018", en.decl->line, en.decl->col, "enum " + en.name + " contains itself");
        en.state = 1;
        const ModScope& ms = ScopeOf(en.module);
        const auto* savedBind = bind;
        bind = en.tbind.empty() ? nullptr : &en.tbind;
        en.tagType = i32;
        if (en.decl->base) {
            en.tagType = Resolve(*en.decl->base, ms);
            if (!en.tagType->IsInt())
                Fail("OS2002", en.decl->base->line, en.decl->base->col, "an enum's number is an integer type, not " + en.tagType->name);
        }
        bool payload = false;
        for (const VariantDecl& v : en.decl->variants) payload = payload || !v.fields.empty();
        int dataAlign = 1;
        std::vector<std::vector<const Type*>> types;
        std::set<std::string> names;
        i128 next = 0;
        std::map<std::string, int> seenValue;
        en.variants.clear();
        for (const VariantDecl& v : en.decl->variants) {
            if (!names.insert(v.name).second)
                Fail("OS2004", v.line, v.col, "case `" + v.name + "` is already defined in " + en.name);
            VariantInfo vi;
            vi.name = v.name;
            vi.decl = &v;
            if (v.value) {
                if (payload) FailAt("OS2052", *v.value, "only a plain enum (no case carries data) gives its cases numbers");
                next = SizeConst(*v.value, ms);
            }
            if (!Fits(next, en.tagType))
                Fail("OS2003", v.line, v.col, Dec(next) + " does not fit in " + en.tagType->name);
            auto dupv = seenValue.find(Dec(next));
            if (dupv != seenValue.end())
                Fail("OS2004", v.line, v.col, "the number " + Dec(next) + " is already used by case `" +
                                                  en.decl->variants[static_cast<std::size_t>(dupv->second)].name + "`");
            seenValue[Dec(next)] = static_cast<int>(en.variants.size());
            vi.value = next++;
            std::vector<const Type*> ft;
            std::set<std::string> fnames;
            for (const FieldDecl& fd : v.fields) {
                if (!fnames.insert(fd.name).second)
                    Fail("OS2004", fd.line, fd.col, "`" + fd.name + "` is already used in case " + v.name);
                const Type* t = Resolve(*fd.type, ms);
                if (ContainsSlice(t)) Fail("OS2011", fd.line, fd.col, "a slice in an enum case is not in the language yet (stage 5: borrows)");
                if (t->kind == Type::Kind::Struct) Layout(t->structId);
                if (t->kind == Type::Kind::Enum) LayoutEnum(t->enumId);
                if (t->align > dataAlign) dataAlign = t->align;
                ft.push_back(t);
            }
            types.push_back(ft);
            en.variants.push_back(vi);
        }
        // `Case(from E e)` (round E1, X14): one value, the error it is made from; one case for each error type
        std::map<const Type*, std::string> fromCases;
        for (std::size_t i = 0; i < en.decl->variants.size(); ++i) {
            const VariantDecl& v = en.decl->variants[i];
            for (const FieldDecl& fd : v.fields) {
                if (!fd.isFrom) continue;
                if (v.fields.size() != 1)
                    Fail("OS2106", fd.line, fd.col, "a case written with `from` carries one value, the error it is made from: `" +
                                                        v.name + "(from " + types[i][0]->name + " e)`");
                auto dup = fromCases.find(types[i][0]);
                if (dup != fromCases.end())
                    Fail("OS2106", fd.line, fd.col, "two cases of " + en.name + " are made from " + types[i][0]->name + ": `" +
                                                        dup->second + "` and `" + v.name + "` (an error of " + types[i][0]->name +
                                                        " could become either)");
                fromCases[types[i][0]] = v.name;
            }
        }
        int tagSize = en.tagType->size;
        int start = tagSize % dataAlign ? tagSize + dataAlign - tagSize % dataAlign : tagSize;
        int biggest = 0;
        for (std::size_t i = 0; i < en.variants.size(); ++i) {
            int off = start;
            for (std::size_t k = 0; k < types[i].size(); ++k) {
                const Type* t = types[i][k];
                if (off % t->align) off += t->align - off % t->align;
                en.variants[i].fields.push_back(FieldInfo{en.decl->variants[i].fields[k].name, t, off});
                off += t->size;
            }
            if (off - start > biggest) biggest = off - start;
        }
        Type* t = en.type;
        t->payload = payload;
        t->isSigned = en.tagType->isSigned;
        int align = payload ? (dataAlign > en.tagType->align ? dataAlign : en.tagType->align) : en.tagType->align;
        int size = payload ? start + biggest : tagSize;
        if (size % align) size += align - size % align;
        t->size = size;
        t->align = align;
        en.state = 2;
        bind = savedBind;
    }
    // `E.Case` where `base` names the enum E (maybe `lib.E`): the enum, or null when base is not an enum's name.
    EnumInfo* EnumOfName(const Expr& base) {
        if (base.kind == ExprKind::Name && Lookup(base.text) == -1 && !mod->imports.count(base.text) &&
            !mod->consts.count(base.text) && !mod->globals.count(base.text) && !ThisField(base.text))
            return FindEnum(base.text, *mod, base.line, base.col);
        if (base.kind == ExprKind::Field && base.kids.size() == 1 && IsModuleAlias(*base.kids[0]))
            return FindEnum(base.kids[0]->text + "." + base.text, *mod, base.line, base.col);
        return nullptr;
    }
    int VariantIndex(const EnumInfo& en, const std::string& name) const {
        for (std::size_t i = 0; i < en.variants.size(); ++i)
            if (en.variants[i].name == name) return static_cast<int>(i);
        return -1;
    }
    std::string CaseList(const EnumInfo& en) const {
        std::string out;
        for (std::size_t i = 0; i < en.variants.size(); ++i) out += (i ? ", " : "") + en.variants[i].name;
        return out;
    }
    // A type that can cross the C boundary (section 21): numbers, bool, pointers, and structs of those (arrays of them
    // inside a struct too). Their layout is C's: fields in order at natural alignment (the compiler never reorders).
    static bool CLayout(const Type* t, bool inStruct) {
        switch (t->kind) {
        case Type::Kind::Int: case Type::Kind::Float: case Type::Kind::Bool: case Type::Kind::Ptr: return true;
        case Type::Kind::CFunc: return true;  // a code address (design note 41)
        case Type::Kind::Array: return inStruct && CLayout(t->elem, true);
        default: return false;
        }
    }
    void NeedCType(const Type* t, int line, int col) {
        // wasm32: a string_view crosses to JavaScript as its address and length, which the loader turns into a
        // JavaScript string (and back)
        if (target == Target::Wasm32 && t->kind == Type::Kind::Str) return;
        // wasm32: a slice of numbers (`int[]`, `double[]`, `const unsigned char[]`...) crosses as its address and
        // length too: the loader copies a JavaScript typed array (or array) into the program's heap for the call and the
        // changed values back, and gives a JavaScript function a typed array
        if (target == Target::Wasm32 && t->kind == Type::Kind::Slice && t->elem &&
            (t->elem->kind == Type::Kind::Int || t->elem->kind == Type::Kind::Float || t->elem->kind == Type::Kind::Char))
            return;
        // wasm32: what crosses to JavaScript is one number each (the loader's wrapper gives it a JavaScript type), or a
        // struct in C's layout (checked below), which travels by its address and is a JavaScript object to the page
        if (target == Target::Wasm32 && ((t->IsAggregate() && t->kind != Type::Kind::Struct) || t->isClass))
            Fail("OS2264", line, col,
                 "on wasm32 only numbers, bool, char, plain enums, pointers, string_view, slices of numbers and structs of "
                 "numbers cross to JavaScript (" + t->name + " does not); pass a ptr<T> and read the memory "
                 "(docs/design/okayscript_wasm.md)");
        bool ok = CLayout(t, false);
        if (t->isClass)
            Fail("OS2041", line, col,
                 "a reference to a class object (" + t->name + ") cannot cross the C boundary: C does not keep the object's "
                 "count; pass numbers or a struct of them (design note 38)");
        if (t->kind == Type::Kind::Struct) {
            Layout(t->structId);
            ok = true;
            std::vector<const Type*> todo{t};
            while (!todo.empty()) {
                const Type* s = todo.back();
                todo.pop_back();
                for (const FieldInfo& fi : P.structs[static_cast<std::size_t>(s->structId)].fields) {
                    const Type* ft = fi.type;
                    while (ft->kind == Type::Kind::Array) ft = ft->elem;
                    if (ft->kind == Type::Kind::Struct && !ft->isClass) todo.push_back(ft);
                    else if (!CLayout(ft, true)) ok = false;
                }
            }
        }
        if (t->kind == Type::Kind::Func)
            Fail("OS2041", line, col,
                 "a function value (" + t->name + ") cannot cross the C boundary: a closure carries its captures, which "
                 "C cannot call with; export a plain function and call it from C instead");
        if (!ok)
            Fail("OS2041", line, col,
                 t->name + " cannot cross the C boundary: use numbers, bool, pointers, or structs of them (a string_view is ptr<unsigned char> "
                 "and a length; a char is an unsigned int)");
    }

    // An error type (design note 35): an enum. One of up to 8 bytes that owns nothing travels in the second result
    // register as its bytes plus one (0 means no error; plus one cannot overflow to 0, as checked here); a larger one, or
    // one that owns something, is written to a slot the caller gives (design notes 52 and 54).
    void ErrorType(const Type* t, int line, int col) {
        if (t->kind == Type::Kind::Param) return;  // design note 71: `throws E` of a generic: checked in each instance
        if (t->kind != Type::Kind::Enum)
            Fail("OS2093", line, col, "an error type is an enum whose cases say what went wrong, found " + t->name);
        // Over 8 bytes (design note 52) or owning something (design note 54): written to a slot the caller gives, not
        // carried in the register.
        if (t->size > 8 || NeedsCleanup(t)) return;
        if (t->size != 1 && t->size != 2 && t->size != 4 && t->size != 8)
            Fail("OS2093", line, col, "the error type " + t->name + " takes " + std::to_string(t->size) +
                                          " bytes: an error of up to 8 bytes is 1, 2, 4 or 8 bytes (it travels in a register)");
        const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
        if (!t->payload && t->size == 8)
            Fail("OS2093", line, col, "the error type " + t->name + " has a 64-bit number: give it 32 bits or fewer (`enum " +
                                          en.name + " : int`)");
        if (t->payload && en.tagType->size < 4 &&
            en.variants.size() + 1 >= (std::size_t{1} << (8 * en.tagType->size)))
            Fail("OS2093", line, col, "the error type " + t->name + " has too many cases for its tag");
    }

    void Signature(FuncInfo& f) {
        const ModScope& ms = ScopeOf(f.module);
        const auto* savedBind = bind;
        bind = f.tbind.empty() ? nullptr : &f.tbind;
        struct Restore {
            const std::map<std::string, const Type*>*& b;
            const std::map<std::string, const Type*>* v;
            ~Restore() { b = v; }
        } restore{bind, savedBind};
        f.params.clear();
        f.vars.clear();
        f.modes.clear();
        if (f.methodOf >= 0) {
            // `this`: the struct the method is called on (passed by its address unless the method takes it with `own`)
            const StructInfo& si = P.structs[static_cast<std::size_t>(f.methodOf)];
            // a class's method gets the reference itself in every mode (design note 38): its fields are the object's,
            // changeable through any reference; `ref this` (Init, Cleanup) says nothing more there
            const ParamMode tm = si.isClass ? ParamMode::Read : f.decl->thisMode;
            f.params.push_back(si.type);
            f.modes.push_back(tm);
            VarInfo v;
            v.name = "this";
            v.type = si.type;
            v.isParam = true;
            v.mode = tm;
            v.isRef = tm == ParamMode::Ref;
            v.borrowed = tm != ParamMode::Own;
            v.line = f.decl->line;
            f.vars.push_back(v);
        }
        f.result = f.decl->result ? Resolve(*f.decl->result, ms) : voidT;
        if (f.decl->result && !f.decl->refResult)
            StackFits(f.result, f.decl->result->line, f.decl->result->col, "the result of `" + ShownName(f) + "`");
        if (f.decl->result && f.module != "okay.sync")
            GuardStays(f.result, "the result of `" + ShownName(f) + "`", f.decl->result->line, f.decl->result->col);
        f.refResult = f.decl->refResult;
        if (f.refResult && f.cAbi)
            Fail("OS2040", f.decl->line, f.decl->col, "a `ref` result cannot cross the C boundary: return a pointer");
        // wasm32: a JavaScript function may not give back a string_view: nothing would own its bytes
        if (f.cAbi && f.isExtern && target == Target::Wasm32 && f.result->kind == Type::Kind::Str)
            Fail("OS2264", f.decl->result->line, f.decl->result->col,
                 "a JavaScript function (`extern \"C\"` on wasm32) cannot give back a string_view: nothing would own its "
                 "bytes; take a buffer and a length and fill it, or give the length first");
        if (f.cAbi && f.result != voidT) NeedCType(f.result, f.decl->result->line, f.decl->result->col);
        if (ContainsSlice(f.result) && f.cAbi)  // round E6 (X22): a slice result is a view, checked by the view rule
            Fail("OS2041", f.decl->result->line, f.decl->result->col,
                 "a slice cannot cross the C boundary as a result: return a pointer and a length");
        f.error = nullptr;
        if (f.decl->errorType) {  // `throws E` (design note 35)
            const TypeRef& er = *f.decl->errorType;
            f.error = Resolve(er, ms);
            ErrorType(f.error, er.line, er.col);
            auto refuse = [&](const std::string& why) {
                Fail("OS2095", er.line, er.col, "`" + ShownName(f) + "` cannot throw: " + why);
            };
            if (f.cAbi)
                refuse("an `export \"C\"` function is called by C, which cannot see an error of ours (return an error "
                       "code instead: catch the error inside and return a number)");
            if (f.methodOf >= 0 && (f.decl->name == "Init" || f.decl->name == "Cleanup"))
                refuse(f.decl->name == "Init" ? "a constructor cannot pass an error: `T(args)` has no `try` (write a function "
                                                "that makes the value and throws)"
                                              : "a destructor runs on every way out, where no one could handle the error");
        }
        std::set<std::string> names;
        for (const Param& p : f.decl->params) {
            if (!names.insert(p.name).second)
                Fail("OS2004", p.line, p.col, "parameter `" + p.name + "` is already defined");
            if (ms.consts.count(p.name) || ms.globals.count(p.name))
                Fail("OS2004", p.line, p.col, "`" + p.name + "` is already defined at the top of the module");
            if (f.methodOf >= 0) {
                for (const FieldDecl& fi : P.structs[static_cast<std::size_t>(f.methodOf)].decl->fields)
                    if (fi.name == p.name)
                        Fail("OS2004", p.line, p.col, "`" + p.name + "` is already a field of " +
                                                          P.structs[static_cast<std::size_t>(f.methodOf)].name);
            }
            const Type* t = Resolve(*p.type, ms);
            if (p.mode != ParamMode::Ref) StackFits(t, p.type->line, p.type->col, "parameter `" + p.name + "`");
            if (f.cAbi) NeedCType(t, p.type->line, p.type->col);
            if (p.def && p.mode == ParamMode::Ref)
                FailAt("OS2066", *p.def, "a `ref` parameter cannot have a default value: it lends a place the caller has");
            if (!p.def && &p != &f.decl->params.front() && (&p - 1)->def)
                Fail("OS2066", p.line, p.col,
                     "`" + p.name + "` needs a default value too: the parameters with default values come last");
            f.params.push_back(t);
            f.modes.push_back(p.mode);
            VarInfo v;
            v.name = p.name;
            v.type = t;
            v.isParam = true;
            v.line = p.line;
            v.mode = p.mode;
            v.isRef = p.mode == ParamMode::Ref;
            v.borrowed = p.mode != ParamMode::Own;
            f.vars.push_back(v);
        }
        f.refChangeable = false;
        for (ParamMode m : f.modes) f.refChangeable = f.refChangeable || m == ParamMode::Ref;
        // round E6 (X12): a copy made for lambdas takes their own types; a function that takes a function value keeps its
        // declaration unchecked, for such copies
        for (const auto& o : f.paramOverride) {
            f.params[static_cast<std::size_t>(o.first)] = o.second;
            f.vars[static_cast<std::size_t>(o.first)].type = o.second;
        }
        if (!f.pristine && f.decl && f.decl->body && !f.checked && !f.isLambda)
            for (std::size_t i = 0; i < f.params.size(); ++i)
                if (f.params[i]->kind == Type::Kind::Func && !f.params[i]->plainFn && f.modes[i] == ParamMode::Read) {
                    f.pristine = std::make_shared<FuncDecl>(CloneFunc(*f.decl));
                    break;
                }
    }

    // ---- bodies
    void Body(FuncInfo& f) {
        const int failsBefore = failCount_;
        std::set<std::string> outerPoisoned;
        outerPoisoned.swap(poisoned_);  // a body checked in the middle of another (a constant's call) has its own names
        struct PutBack {
            std::set<std::string>& into;
            std::set<std::string>& from;
            ~PutBack() { into.swap(from); }
        } putBack{poisoned_, outerPoisoned};
        fn = &f;
        mod = &ScopeOf(f.module);
        bind = f.tbind.empty() ? nullptr : &f.tbind;
        scopes.assign(1, {});
        flow = Flow{};
        flow.set.assign(f.vars.size(), 1);
        for (std::size_t i = 0; i < f.vars.size(); ++i) scopes[0][f.vars[i].name] = static_cast<int>(i);
        unsafeDepth = f.isUnsafe ? 1 : 0;
        localConsts.clear();
        loops.clear();
        tries.clear();
        deferDepth_ = 0;
        defers_.clear();
        deferSets_.clear();
        // each default value is checked here once, so a mistake in one is found even if no call uses it
        const std::size_t off = f.methodOf >= 0 ? 1 : 0;
        for (std::size_t i = 0; i < f.decl->params.size(); ++i) {
            if (!f.decl->params[i].def) continue;
            std::unique_ptr<Expr> d = CloneExpr(f.decl->params[i].def.get());
            CheckOutside(*d, f.params[i + off], f.module, &f.tbind);
        }
        if (f.decl->isAsync && !f.templateCheck) AsyncDecl(f);  // design note 73
        const int unrolledBefore = unrolled_;
        CtorFieldsBegin(f);
        BlockStmts(*f.decl->body);
        // design note 117: a statement of the body failed (and was kept): the body is not whole, so what is said about
        // its end would only follow from that, and whoever asked for this body must not use it
        if (failCount_ != failsBefore) {
            NoteWarnVars(f);  // the variables its good statements declared are still known
            ctorFields_.clear();
            ctorFn_ = nullptr;
            fn = nullptr;
            bind = nullptr;
            Poisoned();
        }
        if (!flow.dead) CtorFieldsSetCheck(f.decl->line, f.decl->col, "can reach its end");
        ctorFields_.clear();
        ctorFn_ = nullptr;
        // the generated `main` of a program file (design note 65) may end without `return`: the exit code is then 0
        if (!flow.dead && f.result != voidT && !f.decl->generated)
            Fail("OS2008", f.decl->line, f.decl->col, "`" + f.display + "` can reach its end without returning a value");
        if (unrolled_ != unrolledBefore) Tidy(*f.decl->body);  // round E3: the unrolled copies as code written by hand
        f.viewsChecked = true;
        NoteWarnVars(f);
        fn = nullptr;
        bind = nullptr;
    }
    // Design note 117 (warnings): the variables Warn.cpp would report as unused that this function declares: met, and
    // whether holding one is its use (its type has cleanup: a lock's guard, a file, anything that frees).
    void NoteWarnVars(const FuncInfo& f) {
        if (!report_ || !report_->warn || f.file < 0 || static_cast<std::size_t>(f.file) >= report_->warn->size()) return;
        std::vector<WarnVar>& vars = (*report_->warn)[static_cast<std::size_t>(f.file)].vars;
        for (WarnVar& w : vars) {
            if (w.cleanup) continue;
            for (const VarInfo& v : f.vars)
                if (v.line == w.d.line && v.name == w.name) {
                    w.seen = true;
                    if (!v.type || v.isRef || v.refLocal || NeedsCleanup(v.type)) w.cleanup = true;
                }
        }
    }

    // Design note 22.1, "Fields a constructor sets": `T(args)` starts as zeros and then runs the constructor. A field
    // whose type needs cleanup and cannot start as zeros (it has a constructor and no @zeroable, an `fs.File`) does not
    // hold a value of its type until the constructor sets it, so: the constructor must set it on every path (OS2250),
    // must not read it or use `this` as a whole before then (OS2250), and its first `=` cleans up no old value.
    void CtorFieldsBegin(FuncInfo& f) {
        ctorFields_.clear();
        ctorWhy_.clear();
        ctorFn_ = nullptr;
        if (f.methodOf < 0 || f.defaultOf >= 0 || f.decl->name != "Init") return;
        const StructInfo& si = P.structs[static_cast<std::size_t>(f.methodOf)];
        for (const FieldInfo& fi : si.fields) {
            const FieldDecl* fd = nullptr;
            for (const FieldDecl& d : si.decl->fields)
                if (d.name == fi.name) fd = &d;
            std::string why;
            if (!fd || fd->init || fd->isWeak || !NeedsCleanup(fi.type) || Zeroable(fi.type, why)) continue;
            const std::string hidden = "$set " + fi.name;  // not a name code can write
            int v = -1;
            for (std::size_t i = 0; i < f.vars.size(); ++i)
                if (f.vars[i].ctorField && f.vars[i].name == hidden) v = static_cast<int>(i);
            if (v < 0) {
                v = NewVar(hidden, boolT, fd->line, false, fd->col);
                f.vars[static_cast<std::size_t>(v)].ctorField = true;
            }
            if (static_cast<std::size_t>(v) < flow.set.size()) flow.set[static_cast<std::size_t>(v)] = 0;
            ctorFields_[fi.name] = v;
            ctorWhy_[fi.name] = why;
        }
        if (!ctorFields_.empty()) ctorFn_ = &f;
    }
    // The fields of CtorFieldsBegin not set on every path to here, as "`a` (why it has no zero)" (empty when all are
    // set; the first such field is named).
    std::string CtorFieldsUnset() const {
        if (fn != ctorFn_) return "";
        for (const auto& cf : ctorFields_)
            if (!IsSet(cf.second)) return "`" + cf.first + "`, which cannot start as zeros (" + ctorWhy_.at(cf.first) + ")";
        return "";
    }
    void CtorFieldsSetCheck(int line, int col, const std::string& what) {
        const std::string unset = CtorFieldsUnset();
        if (unset.empty()) return;
        const StructInfo& si = P.structs[static_cast<std::size_t>(ctorFn_->methodOf)];
        Fail("OS2250", line, col, "the constructor of " + si.name + " " + what + " without setting " + unset +
                                      ": set it on every path before then");
    }

    int Lookup(const std::string& name) const {
        for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
            auto f = it->find(name);
            if (f != it->end()) return f->second;
        }
        return -1;
    }
    bool IsImportAlias(const std::string& name) const { return Lookup(name) == -1 && mod->imports.count(name); }

    // A new local name: not used by another local, a local constant, or a constant or variable of the module (a
    // name never hides another one).
    void CheckNewName(const std::string& name, int line, int col) {
        int raw = Lookup(name);
        int prev = 0;
        if (raw >= 0) prev = fn->vars[static_cast<std::size_t>(raw)].line;
        else if (raw <= -2) prev = localConsts[static_cast<std::size_t>(-2 - raw)].line;
        else if (mod->consts.count(name)) prev = P.consts[static_cast<std::size_t>(mod->consts.at(name))].decl->line;
        else if (mod->globals.count(name)) prev = P.globals[static_cast<std::size_t>(mod->globals.at(name))].decl->line;
        else if (const VarInfo* ov = OuterVar(name)) prev = ov->line;
        else if (const FieldDecl* fd = ThisField(name))
            Fail("OS2004", line, col, "`" + name + "` is already a field of " + P.structs[static_cast<std::size_t>(Outermost()->methodOf)].name +
                                          " (line " + std::to_string(fd->line) + ")");
        else return;
        Fail("OS2004", line, col, "`" + name + "` is already defined (line " + std::to_string(prev) + ")");
    }
    // Inside a lambda, a variable of the code around it called `name` (a lambda's names do not hide those), or null.
    const VarInfo* OuterVar(const std::string& name) const {
        if (frames.empty() || !fn || fn != frames.back().lam) return nullptr;
        for (const LambdaFrame& fr : frames)
            for (const auto& sc : fr.outside.scopes) {
                auto f = sc.find(name);
                if (f != sc.end() && f->second >= 0) return &fr.outside.fn->vars[static_cast<std::size_t>(f->second)];
            }
        return nullptr;
    }
    // Inside a method, the field `name` of the struct it belongs to, or null.
    const FieldDecl* ThisField(const std::string& name) const {
        const FuncInfo* o = Outermost();
        if (!o || o->methodOf < 0 || o->defaultOf >= 0) return nullptr;  // a default body sees no fields
        for (const FieldDecl& fd : P.structs[static_cast<std::size_t>(o->methodOf)].decl->fields)
            if (fd.name == name) return &fd;
        return nullptr;
    }
    // ---- visibility (owner point 3, design note 75)
    int RootStruct(int sid) const { return native::RootStruct(P, sid); }
    // Whether the code being checked may use a member of struct `sid` that has visibility `vis` and is declared in module
    // `declModule`: a public one anywhere; an internal one in that module; a private one in the code of the type itself
    // (its methods, constructor, destructor and accessors, the lambdas inside them, and the `extend` methods written in
    // that module). An interface's default body that the type took sees what the type sees (okay.meta only reaches
    // fields there, and the type asked for the body by listing the interface).
    bool Sees(int sid, Visibility vis, const std::string& declModule) const {
        if (vis == Visibility::Public) return true;
        const FuncInfo* o = Outermost();
        if (o && o->methodOf >= 0 && o->defaultOf >= 0 && RootStruct(o->methodOf) == RootStruct(sid)) return true;
        return MemberSeen(P, sid, vis, declModule, mod ? mod->name : std::string(), o ? o->methodOf : -1);
    }
    // The visibility word a use here needs, for the message and the migration tool: `internal` when the use is in the
    // member's own module (a private member used outside its type), else `public`.
    std::string NeededWord(Visibility vis, const std::string& declModule) const {
        return vis == Visibility::Private && mod && SameModule(mod->name, declModule) ? "internal" : "public";
    }
    // OS2190: `what` (a member of `owner`, declared at file:line:col) is not visible here. With the migration tool's
    // list (okayscript check --visibility-list), the word it needs is noted and checking goes on.
    void Hidden(int line, int col, const std::string& what, const std::string& owner, Visibility vis,
                const std::string& declModule, int file, int dline, int dcol, const std::string& more = "") {
        const std::string at = P.files[static_cast<std::size_t>(file)]->path + ":" + std::to_string(dline) + ":" + std::to_string(dcol);
        const std::string word = NeededWord(vis, declModule);
        if (std::vector<std::string>* list = VisibilityListOut()) {
            list->push_back(at + ": " + word);
            return;
        }
        std::string msg;
        if (vis == Visibility::Internal)
            msg = what + " is internal to module `" + declModule + "`: other modules cannot use it (add `public` before its "
                                                                      "declaration, " + at + ")";
        else if (word == "internal")
            msg = what + " is private to " + owner + ": only " + owner + "'s own code may use it (add `internal` before its "
                  "declaration, " + at + ", to use it anywhere in module `" + declModule + "`, or `public` for every module)";
        else
            msg = what + " is private to " + owner + ": only " + owner + "'s own code may use it (add `public` before its "
                  "declaration, " + at + ")";
        Fail("OS2190", line, col, msg + more);
    }
    // The field k of struct sid, used at line:col: OS2190 unless it is visible here.
    void NeedField(int sid, std::size_t k, int line, int col, const std::string& more = "") {
        const StructInfo& si = P.structs[static_cast<std::size_t>(sid)];
        const FieldDecl& fd = si.decl->fields[k];
        if (Sees(sid, fd.vis, si.module)) return;
        Hidden(line, col, "the field `" + fd.name + "`", si.name, fd.vis, si.module, ScopeOf(si.module).file,
               fd.declLine ? fd.declLine : fd.line, fd.declLine ? fd.declCol : fd.col, more);
    }
    // The method g of struct sid (a constructor, an accessor, or any other), called at line:col: OS2190 unless visible.
    void NeedMethod(int sid, const FuncInfo& g, int line, int col) {
        const FuncDecl& d = *g.decl;
        if (g.defaultOf >= 0 || Sees(sid, d.vis, g.module)) return;
        const std::string& owner = P.structs[static_cast<std::size_t>(sid)].name;
        std::string what = d.name == "Init" ? owner + "'s constructor" : "the method `" + d.name + "`";
        if (!d.propertyOf.empty())
            what = d.name.compare(0, 4, "get_") == 0
                       ? "reading the property `" + d.propertyOf + "`"
                       : "setting the property `" + d.propertyOf + "`";
        Hidden(line, col, what, owner, d.vis, g.module, g.file, d.declLine ? d.declLine : d.line,
               d.declLine ? d.declCol : d.col);
    }
    // The fields of struct sid that okay.meta shows here (design note 75): those visible at the use site, in declaration
    // order. Inside the type (and in the default bodies it took) that is every field.
    std::vector<std::size_t> MetaFields(int sid) const {
        const StructInfo& si = P.structs[static_cast<std::size_t>(sid)];
        std::vector<std::size_t> out;
        for (std::size_t k = 0; k < si.fields.size(); ++k)
            if (Sees(sid, si.decl->fields[k].vis, si.module)) out.push_back(k);
        return out;
    }

    // Inside a method, whether `name` is a property of the struct it belongs to (design note 75): written on its own, it
    // is `this.name`, as a field is.
    bool ThisProperty(const std::string& name) const {
        if (!propertyNames_.count(name)) return false;
        const FuncInfo* o = Outermost();
        if (!o || o->methodOf < 0 || o->defaultOf >= 0) return false;
        const StructInfo& si = P.structs[static_cast<std::size_t>(o->methodOf)];
        return HasAccessor(si, name, true) || HasAccessor(si, name, false);
    }
    // Whether struct si has the `get` (or `set`) accessor of a property `name`: its method "get_name" ("set_name"),
    // which a property made (a method a person named get_x is no accessor).
    bool HasAccessor(const StructInfo& si, const std::string& name, bool get) const {
        auto m = si.methods.find((get ? "get_" : "set_") + name);
        return m != si.methods.end() && P.funcs[static_cast<std::size_t>(m->second)].decl->propertyOf == name;
    }
    // The call `base.method(args)` (base already checked: prechecked), for a property's accessors.
    static std::unique_ptr<Expr> AccessorCall(std::unique_ptr<Expr> base, const std::string& method, int line, int col) {
        auto callee = std::make_unique<Expr>();
        callee->kind = ExprKind::Field;
        callee->text = method;
        callee->line = line;
        callee->col = col;
        callee->kids.push_back(std::move(base));
        auto call = std::make_unique<Expr>();
        call->kind = ExprKind::Call;
        call->line = line;
        call->col = col;
        call->kids.push_back(std::move(callee));
        return call;
    }
    // `x.Area` where Area is a property of x's struct (design note 75): the call of its `get` accessor, the same tree as
    // a method call `x.Area()`, so it costs what that call costs (nothing once the accessor is inlined).
    const Type* PropertyRead(Expr& e, const Type* bt) {
        const StructInfo& si = P.structs[static_cast<std::size_t>(bt->structId)];
        if (!HasAccessor(si, e.text, true))
            Fail("OS2198", e.line, e.col, "the property `" + e.text + "` of " + si.name + " has no `get`: it can only be set");
        if (e.refArg)
            Fail("OS2198", e.line, e.col, "`" + e.text + "` is a property (its value comes from its `get`): it cannot be lent "
                                          "with `ref`; put it in a variable, or lend the field it reads");
        e.kids[0]->prechecked = true;  // checked by the caller
        std::unique_ptr<Expr> call = AccessorCall(std::move(e.kids[0]), "get_" + e.text, e.line, e.col);
        call->parens = e.parens;
        call->ownArg = e.ownArg;
        e = std::move(*call);
        return CheckInner(e, nullptr);
    }
    // Whether the expression holds a call (an accessor's own call included), which `x.P += v` would run twice.
    static bool HasCall(const Expr& e) {
        if (e.kind == ExprKind::Call || e.kind == ExprKind::Index) return true;
        for (const auto& k : e.kids)
            if (k && HasCall(*k)) return true;
        return false;
    }
    // `x.Area = v`, `x.Hp += v`, `x.Hp++` (or `Hp = v` inside a method) where the name is a property (design note 75):
    // the statement becomes a call of its `set` accessor with the new value (for `op=` and `++`/`--`, the value its
    // `get` gives, changed). False (nothing changed) when the target is not a property.
    bool PropertyWrite(Stmt& s) {
        Expr& target = *s.target;
        if (!propertyNames_.count(target.text)) return false;  // no struct has a property of that name
        if (target.kind == ExprKind::Name && !ToThisField(target)) return false;
        if (target.kind != ExprKind::Field) return false;
        Expr& base = *target.kids[0];
        if (base.kind == ExprKind::Name && base.qual.empty() &&
            (IsModuleAlias(base) || IsImportAlias(base.text) || EnumOfName(base)))
            return false;
        const bool twice = !(s.kind == StmtKind::Assign && s.op == "=");
        const bool calls = HasCall(base);
        std::unique_ptr<Expr> again = twice ? CloneExpr(&base) : nullptr;  // before checking changes the tree
        const Type* bt = Check(base, nullptr);
        base.prechecked = true;  // Target (when it is not a property) or the accessor call reads the annotations
        if (bt->kind != Type::Kind::Struct) return false;
        const StructInfo& si = P.structs[static_cast<std::size_t>(bt->structId)];
        for (const FieldInfo& f : si.fields)
            if (f.name == target.text) return false;
        const std::string name = target.text;
        const bool hasGet = HasAccessor(si, name, true), hasSet = HasAccessor(si, name, false);
        if (!hasGet && !hasSet) return false;
        if (!hasSet)
            Fail("OS2198", target.line, target.col, "the property `" + name + "` of " + si.name + " has no `set`: it can only be read");
        std::unique_ptr<Expr> value;
        if (!twice) {
            value = std::move(s.expr);
        } else {
            if (!hasGet)
                Fail("OS2198", target.line, target.col, "the property `" + name + "` of " + si.name + " has no `get`, so `" + s.op +
                                                            "` cannot read it first: write `" + PlaceText(target) + " = value`");
            if (calls)
                Fail("OS2198", target.line, target.col, "`" + s.op + "` on the property `" + name + "` reads it and then sets it, "
                                                        "so the code before `." + name + "` would run twice: put that value "
                                                        "in a variable first");
            auto sum = std::make_unique<Expr>();
            sum->kind = ExprKind::Binary;
            sum->line = s.opLine;
            sum->col = s.opCol;
            sum->kids.push_back(AccessorCall(std::move(again), "get_" + name, target.line, target.col));
            if (s.kind == StmtKind::IncDec) {
                sum->op = s.op == "++" ? "+" : "-";
                auto one = std::make_unique<Expr>();
                one->kind = ExprKind::Int;
                one->text = "1";
                one->line = s.opLine;
                one->col = s.opCol;
                sum->kids.push_back(std::move(one));
            } else {
                sum->op = s.op.substr(0, s.op.size() - 1);  // `+=` gives `+`, `+%=` gives `+%`
                sum->kids.push_back(std::move(s.expr));
            }
            value = std::move(sum);
        }
        std::unique_ptr<Expr> call = AccessorCall(std::move(target.kids[0]), "set_" + name, target.line, target.col);
        call->kids.push_back(std::move(value));
        s.kind = StmtKind::ExprStmt;
        s.target.reset();
        s.op.clear();
        s.expr = std::move(call);
        Check(*s.expr, nullptr);
        Consume(*s.expr, false);
        return true;
    }

    // Inside a method made from an interface's default body: whether it may use the method `name` of `this` (only the
    // interface's own methods; everything else of the struct is out of its sight).
    bool DefaultSees(const std::string& name) const {
        const FuncInfo* o = Outermost();
        if (!o || o->defaultOf < 0) return true;
        for (const FuncInfo& m : P.ifaces[static_cast<std::size_t>(o->defaultOf)].methods)
            if (m.name == name) return true;
        return false;
    }
    // A name that is a field or method of the struct, used on its own inside a default body: say why it is not seen.
    void DefaultUnseenField(const std::string& name, int line, int col) {
        const FuncInfo* o = Outermost();
        if (!o || o->defaultOf < 0) return;
        const StructInfo& si = P.structs[static_cast<std::size_t>(o->methodOf)];
        bool isField = false;
        for (const FieldDecl& fd : si.decl->fields) isField = isField || fd.name == name;
        if (!isField && !si.methods.count(name)) return;
        Expr self;
        self.kind = ExprKind::Name;
        self.text = "this";
        DefaultMember(self, name, line, col);
    }
    // `this.member` inside a default body: refused unless member is one of the interface's methods.
    void DefaultMember(const Expr& base, const std::string& member, int line, int col) {
        const FuncInfo* o = Outermost();
        if (!o || o->defaultOf < 0 || base.kind != ExprKind::Name || base.text != "this" || !base.qual.empty() ||
            DefaultSees(member))
            return;
        const IfaceInfo& ii = P.ifaces[static_cast<std::size_t>(o->defaultOf)];
        Fail("OS2063", line, col,
             "a default body of " + ii.name + " sees only " + ii.name + "'s methods, not `" + member + "` of the struct");
    }
    // Inside a method a field is named on its own (`x` for `this.x`): turn the name into that field access.
    bool ToThisField(Expr& e) {
        if (e.kind != ExprKind::Name || !e.qual.empty() || Lookup(e.text) != -1 || !(ThisField(e.text) || ThisProperty(e.text)))
            return false;
        if (fn && fn->isLambda && Capture(e.text) != -1) return false;
        auto self = std::make_unique<Expr>();
        self->kind = ExprKind::Name;
        self->text = "this";
        self->line = e.line;
        self->col = e.col;
        e.kind = ExprKind::Field;
        e.kids.clear();
        e.kids.push_back(std::move(self));
        return true;
    }
    int NewVar(const std::string& name, const Type* t, int line, bool readOnly, int col = 1) {
        StackFits(t, line, col, "`" + name + "`");
        VarInfo v;
        v.name = name;
        v.type = t;
        v.line = line;
        v.readOnly = readOnly;
        v.depth = static_cast<int>(scopes.size());
        int idx = static_cast<int>(fn->vars.size());
        fn->vars.push_back(v);
        scopes.back()[name] = idx;
        return idx;
    }

    void BlockStmts(const Stmt& block) {
        scopes.emplace_back();
        const std::size_t defersBefore = defers_.size();
        for (const auto& s : block.body) {
            // design note 117: a mistake in one statement is kept and the next statement is checked. Not inside a copy
            // made for a field or a case (FieldLoop adds which one to the message as the mistake passes it).
            if (report_ && metaItems_.empty()) {
                const StmtState before = SaveStmtState();
                try {
                    if (s->kind == StmtKind::Defer) DeferStmt(*s);
                    else Statement(*s);
                } catch (const CompileError& e) {
                    StatementFailed(*s, e, before);
                }
                continue;
            }
            if (s->kind == StmtKind::Defer) DeferStmt(*s);  // round E8: only here, directly in a block
            else Statement(*s);
        }
        defers_.resize(defersBefore);  // the block's `defer`s have run: what they used may move again
        scopes.pop_back();
    }

    // Design note 117: where the checker stood before a statement, to go back to after a mistake inside it.
    struct StmtState {
        FuncInfo* fn;
        ModScope* mod;
        const std::map<std::string, const Type*>* bind;
        std::size_t scopes, loops, tries, defers, deferSets, frames, viewLoops, pointerLoops;
        int unsafeDepth, deferDepth;
        const FuncInfo* instFn;
    };
    StmtState SaveStmtState() const {
        return StmtState{fn, mod, bind, scopes.size(), loops.size(), tries.size(), defers_.size(), deferSets_.size(),
                         frames.size(), viewLoops_.size(), pointerLoopReads_.size(), unsafeDepth, deferDepth_, instFn_};
    }
    void StatementFailed(const Stmt& s, const CompileError& e, const StmtState& st) {
        // a mistake that left a lambda, a constant or a default value on its way here restored their own context;
        // what is left is this function's, cut back to where the statement began
        fn = st.fn;
        mod = st.mod;
        bind = st.bind;
        instFn_ = st.instFn;
        if (scopes.size() > st.scopes) scopes.resize(st.scopes);
        if (loops.size() > st.loops) loops.resize(st.loops);
        if (tries.size() > st.tries) tries.resize(st.tries);
        if (defers_.size() > st.defers) defers_.resize(st.defers);
        if (deferSets_.size() > st.deferSets) deferSets_.resize(st.deferSets);
        while (frames.size() > st.frames) frames.pop_back();
        if (viewLoops_.size() > st.viewLoops) viewLoops_.resize(st.viewLoops);
        if (pointerLoopReads_.size() > st.pointerLoops) pointerLoopReads_.resize(st.pointerLoops);
        unsafeDepth = st.unsafeDepth;
        deferDepth_ = st.deferDepth;
        ClearTransient();
        // the statement may have set, moved or left anything: nothing after it is refused for what it might have done
        flow.dead = false;
        flow.set.assign(fn ? fn->vars.size() : 0, 1);
        flow.moved.clear();
        // a name it was to declare is not there: uses of it are not mistakes of their own
        if (s.kind == StmtKind::VarDecl || s.kind == StmtKind::Const) {
            if (!s.name.empty() && Lookup(s.name) == -1) poisoned_.insert(s.name);
            for (const std::string& n : s.names)
                if (Lookup(n) == -1) poisoned_.insert(n);
        }
        if (e.silent || !instFn_ || instFn_->usedAt.empty() || std::string(e.what()).find(" (in ") != std::string::npos) {
            Record(e, fn ? fn->file : 0);
            return;
        }
        // as InInstance says it when the mistake passes it
        Record(WithMessage(e, std::string(e.what()) + " (in " + instFn_->display + ", used at " + instFn_->usedAt + ")"),
               fn ? fn->file : 0);
    }

    // ---- `defer` (round E8, X25)
    // `defer statement`: the statement is checked here, where it is written (every name it uses must be set here), and
    // runs at every way out of the block (Lower.cpp: an Owned entry of kind kDefer, run by CleanTo). So that what it
    // reads is still there when it runs: it cannot leave its own code (return, throw, a `try` without its own `try`
    // block, break or continue to a loop outside it: OS2184); it cannot move a value out of a variable from outside it,
    // and no variable it uses can be moved until its block ends (OS2185); it cannot use a name that points into another
    // variable or a view (a `match` or `is` name, a `ref` local, a string_view, slice or a struct holding one, a lambda
    // that borrows: OS2186), whose target could change before it runs. A string_view or slice parameter may be used
    // (what it looks into belongs to the caller), and cannot then be set again (OS2185).
    void LeaveDefer(int line, int col, const std::string& what) {
        Fail("OS2184", line, col, what + ": a `defer` runs while its block is being left, so it cannot leave it itself "
                                  "(it may return, throw or break only inside its own code)");
    }
    void DeferStmt(Stmt& s) {
        Stmt& inner = *s.body[0];
        if (inner.kind == StmtKind::VarDecl || inner.kind == StmtKind::Const || inner.kind == StmtKind::Defer)
            Fail("OS2183", inner.line, inner.col,
                 std::string("`defer` runs a statement when its block ends: ") +
                     (inner.kind == StmtKind::Defer ? "a `defer` of a `defer` would run at once (write both in the block)"
                                                    : "a declaration there would end at once (declare it before the `defer`)"));
        std::vector<LoopCtx> savedLoops = std::move(loops);
        std::vector<TryCtx> savedTries = std::move(tries);
        loops.clear();
        tries.clear();
        const Flow before = flow;
        ++deferDepth_;
        deferSets_.push_back(DeferSet{{}, static_cast<int>(fn->vars.size())});
        try {
            Scoped(inner);
        } catch (...) {
            --deferDepth_;
            deferSets_.pop_back();
            loops = std::move(savedLoops);
            tries = std::move(savedTries);
            throw;
        }
        --deferDepth_;
        DeferSet used = std::move(deferSets_.back());
        deferSets_.pop_back();
        loops = std::move(savedLoops);
        tries = std::move(savedTries);
        flow = before;  // it runs later: nothing it sets or ends counts here
        for (int v : used.vars) {
            const VarInfo& vi = fn->vars[static_cast<std::size_t>(v)];
            std::string why;
            if (vi.lentFrom >= 0 || vi.refLocal || (vi.isRef && !vi.isParam))
                why = "points into `" + (vi.lentFrom >= 0 ? fn->vars[static_cast<std::size_t>(vi.lentFrom)].name : std::string("a place")) +
                      "`, which may change before the `defer` runs";
            else if (vi.borrowingClosure)
                why = "holds a lambda that borrows names, which may move before the `defer` runs";
            else if (SeesText(vi.type) && !vi.isParam)
                why = "is a view (" + vi.type->name + "), and what it looks into may change before the `defer` runs";
            if (!why.empty())
                Fail("OS2186", s.line, s.col, "this `defer` uses `" + vi.name + "`, which " + why +
                                                  ": use the value it stands for (copy it into a variable of its own first)");
        }
        // in an outer `defer` being checked (a `defer` inside a deferred block), what this one uses is used by that one too
        for (DeferSet& outer : deferSets_)
            for (int v : used.vars)
                if (v < outer.firstVar) outer.vars.insert(v);
        defers_.push_back(DeferUse{std::move(used.vars), s.line});
    }
    // Name `v` is used here (CheckInner): a `defer` being checked records it (round E8).
    void DeferUsesVar(int v) {
        for (DeferSet& d : deferSets_)
            if (v < d.firstVar) d.vars.insert(v);
    }
    // Variable v's value moves out, or (`set`) a view parameter gets a new value, at line:col: refused while a `defer`
    // that uses it waits, or from inside a `defer` (round E8).
    void DeferMoveCheck(int v, int line, int col, bool set) {
        const std::string& name = fn->vars[static_cast<std::size_t>(v)].name;
        if (!set)
            for (const DeferSet& d : deferSets_)
                if (v < d.firstVar)
                    Fail("OS2185", line, col, "a `defer` cannot move `" + name + "`: it runs when its block ends, and `" +
                                                  name + "` would then be left without a value (pass it without moving)");
        for (const DeferUse& d : defers_)
            if (d.vars.count(v))
                Fail("OS2185", line, col, "`" + name + "` is used by the `defer` on line " + std::to_string(d.line) +
                                              ", which runs when its block ends: " +
                                              (set ? std::string("this view cannot be set to another one before then")
                                                   : std::string("its value cannot move out before then")));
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
        std::size_t nm = a.moved.size() > b.moved.size() ? a.moved.size() : b.moved.size();
        m.moved.assign(nm, {0, 0});
        for (std::size_t i = 0; i < nm; ++i) {
            if (i < a.moved.size() && a.moved[i].first) m.moved[i] = a.moved[i];
            else if (i < b.moved.size()) m.moved[i] = b.moved[i];
        }
        return m;
    }
    void MarkSet(int v) {
        if (v < 0) return;
        if (static_cast<std::size_t>(v) >= flow.set.size()) flow.set.resize(static_cast<std::size_t>(v) + 1, 0);
        flow.set[static_cast<std::size_t>(v)] = 1;
        if (static_cast<std::size_t>(v) < flow.moved.size()) flow.moved[static_cast<std::size_t>(v)] = {0, 0};
    }
    std::pair<int, int> MovedAt(int v) const {
        if (flow.dead || v < 0 || static_cast<std::size_t>(v) >= flow.moved.size()) return {0, 0};
        return flow.moved[static_cast<std::size_t>(v)];
    }
    void MarkMoved(int v, int line, int col) {
        if (static_cast<std::size_t>(v) >= flow.moved.size()) flow.moved.resize(static_cast<std::size_t>(v) + 1, {0, 0});
        flow.moved[static_cast<std::size_t>(v)] = {line, col};
    }
    // Whether local variable v can still be named here (its block has not ended).
    bool InScope(int v) const {
        for (const auto& sc : scopes)
            for (const auto& kv : sc)
                if (kv.second == v) return true;
        return false;
    }
    // Design note 3.1 rule 2 in a loop: a variable from before the loop whose value moves out in the body (and is not
    // set again by the end of the round) would be used moved in the next round.
    void LoopMoves(const Flow& before, const Flow& end, std::size_t outer) {
        if (end.dead) return;
        for (std::size_t i = 0; i < outer && i < end.moved.size(); ++i) {
            if (!end.moved[i].first) continue;
            if (i < before.moved.size() && before.moved[i].first) continue;
            if (!fn->vars[i].viewRoots.empty()) continue;  // a view: ViewLoopEnd decides (only one read in the loop matters)
            // a name that points into another variable (a `ref` local, a pattern name) whose block ended before this loop:
            // lending or changing that variable in the loop "moves" it (ChangedRoot), but it can never be used again
            // (design note 95: a `ref` into a list in one loop, then the list's owner lent in the next loop)
            if (fn->vars[i].lentFrom >= 0 && !InScope(static_cast<int>(i))) continue;
            // design note 101: likewise one still in scope that this loop never reads (`ref var a = s.items.At(0)`,
            // then `Change(ref s)` in a loop): it is ended, and the next round does not use it
            if (fn->vars[i].lentFrom >= 0 && !pointerLoopReads_.empty() && !pointerLoopReads_.back().count(static_cast<int>(i)))
                continue;
            Fail("OS2059", end.moved[i].first, end.moved[i].second,
                 "`" + fn->vars[i].name + "` moves out here inside a loop, so the next round would use it moved (set it "
                 "again before the round ends, or `break` after the move)");
        }
    }
    bool IsSet(int v) const {
        if (flow.dead || (static_cast<std::size_t>(v) < flow.set.size() && flow.set[static_cast<std::size_t>(v)])) return true;
        // a lambda's capture is set (the code around it was checked to have set it); one first captured by a lambda inside
        // a loop of this one is not in the flow from before that loop (design note 71 found it: Start in a `for`)
        return fn && fn->isLambda && std::find(fn->capVars.begin(), fn->capVars.end(), v) != fn->capVars.end();
    }

    void Statement(Stmt& s) {
        awaitAt_ = AwaitSlot(s);  // design note 73
        discardAt_ = s.kind == StmtKind::ExprStmt ? s.expr.get() : nullptr;
        switch (s.kind) {
        case StmtKind::Block:
            BlockStmts(s);
            return;
        case StmtKind::TypeChoice:
            TypeChoice(s);
            return;
        case StmtKind::FieldLoop:  // round E3: unrolled here, one copy per field or case
            FieldLoop(s);
            return;
        case StmtKind::Unsafe:
            ++unsafeDepth;
            BlockStmts(s);
            --unsafeDepth;
            return;
        case StmtKind::Defer:  // round E8: a `defer` directly in a block is DeferStmt (BlockStmts)
            Fail("OS2183", s.line, s.col, "`defer` goes directly in a block (`{ .. }`): here it would run at once");
        case StmtKind::VarDecl: {
            if (!s.names.empty()) {  // `var (a, b) = tuple` (round E6, X18)
                Destructure(s);
                return;
            }
            if (s.byRef) {  // `ref var x = place` (round E6, X21)
                RefLocal(s);
                return;
            }
            CheckNewName(s.name, s.nameLine, s.nameCol);
            const Type* t = nullptr;
            if (s.declType) {
                t = Resolve(*s.declType, *mod);
                if (s.expr && s.expr->kind == ExprKind::StructLit && s.expr->text == "$event")  // a local `event`
                    s.expr->text = TypeRefOf(t, s.line, s.col)->name;
                if (s.expr) Require(*s.expr, Check(*s.expr, t), t);
            } else {
                t = Check(*s.expr, nullptr);
                if (t == voidT) FailAt("OS2002", *s.expr, "expected a value, found void");
            }
            bool keepsBorrow = s.expr && s.expr->kind == ExprKind::Lambda && s.expr->borrowing;
            if (s.expr && !keepsBorrow) Consume(*s.expr, true);
            if (keepsBorrow)  // a lambda that borrows, kept here: what it borrows cannot move while it may run
                for (const auto& k : s.expr->kids)
                    if (k->var >= 0 && !fn->vars[static_cast<std::size_t>(k->var)].lentToClosure)
                        fn->vars[static_cast<std::size_t>(k->var)].lentToClosure = s.nameLine;
            if (!s.expr && t->kind == Type::Kind::Array && NeedsCleanup(t)) {
                std::string why;
                if (!Zeroable(t, why))
                    Fail("OS2054", s.nameLine, s.nameCol,
                         "an array of " + t->elem->name + " without a value would start as zeros, but " + why);
            }
            if (!s.expr && t->kind == Type::Kind::Array) UseInits(t);
            s.var = NewVar(s.name, t, s.nameLine, false, s.nameCol);
            if (s.rangeVar) fn->vars[static_cast<std::size_t>(s.var)].readOnly = true;  // a query's item (round E6)
            if (keepsBorrow) fn->vars[static_cast<std::size_t>(s.var)].borrowingClosure = true;
            if (keepsBorrow)  // round E5: calling it may change what it captures
                for (const auto& k : s.expr->kids)
                    if (k->var >= 0) fn->vars[static_cast<std::size_t>(s.var)].closureCaps.push_back(k->var);
            if (s.expr && SeesText(t)) {  // round E5, the view rule: what the new variable looks into
                std::vector<int> roots;
                ViewRoots(*s.expr, roots);
                KeepView(roots, s.var, false, *s.expr, "`" + s.name + "`");
            }
            if (s.expr && ContainsGuard(t))  // UH-3: the variables its Mutex is inside
                GuardRoots(*s.expr, fn->vars[static_cast<std::size_t>(s.var)].guardOf);
            // An array without a value starts as zeros (the safe start); anything else must be set before it is read.
            if (s.expr || t->kind == Type::Kind::Array) MarkSet(s.var);
            else if (static_cast<std::size_t>(s.var) < flow.set.size()) flow.set[static_cast<std::size_t>(s.var)] = 0;
            return;
        }
        case StmtKind::Const: {
            CheckNewName(s.name, s.nameLine, s.nameCol);
            ConstInfo c;
            c.name = s.name;
            c.line = s.nameLine;
            ComputeConst(c, s.declType.get(), *s.expr);
            localConsts.push_back(c);
            scopes.back()[s.name] = -2 - static_cast<int>(localConsts.size() - 1);
            return;
        }
        case StmtKind::Assign:
        case StmtKind::IncDec: {
            if (PropertyWrite(s)) return;  // design note 75: a property's `set`
            if (MapIndexSet(s)) return;    // design note 215: `m[k] = v` adds a missing key, as `m.Set(k, v)`
            Expr& target = *s.target;
            bool plain = s.kind == StmtKind::Assign && s.op == "=";
            topTarget_ = plain ? &target : nullptr;
            const Type* t = Target(target, plain);
            topTarget_ = nullptr;
            const int changedRoot = RootVar(&target);  // the names that point into it end after the value is read
            if (!defers_.empty() && changedRoot >= 0 && SeesText(fn->vars[static_cast<std::size_t>(changedRoot)].type))
                DeferMoveCheck(changedRoot, s.line, s.col, true);  // round E8: a view parameter a `defer` uses
            if (target.weakField) {
                // `x.parent = p` (design note 38): the weak field refers to p's object without keeping it; `= none` (a
                // `T?`) empties it
                if (!plain) FailAt("OS2096", target, "a `weak` field is only set with `=`");
                const Type* cls = P.enums[static_cast<std::size_t>(t->enumId)].targs[0];
                const Type* rt = Check(*s.expr, t);
                if (rt != cls && rt != t) Require(*s.expr, rt, cls);
                Consume(*s.expr, false);
                ClassLendCheck(target, *s.expr);
                ChangedPlace(target, changedRoot, s.line, s.col);
                return;
            }
            if (s.kind == StmtKind::IncDec && t->kind == Type::Kind::Param) {
                NeedParam(t, kInteger, "`" + s.op + "`", s.opLine, s.opCol);
            } else if (s.kind == StmtKind::IncDec) {
                if (!t->IsInt()) FailAt("OS2012", target, "`" + s.op + "` needs an integer, found " + t->name);
            } else if (!plain && t->kind == Type::Kind::Param) {  // `a += b` on a type parameter (round E2)
                std::string op = s.op.substr(0, s.op.size() - 1);
                NeedParam(t, op == "+" || op == "-" || op == "*" || op == "/" ? kNumber : kInteger, "`" + s.op + "`",
                          s.opLine, s.opCol);
                const bool shift = op == "<<" || op == ">>";
                const Type* rt = Check(*s.expr, shift ? nullptr : t);
                if (shift ? !rt->IsInt() : rt != t) Require(*s.expr, rt, shift ? i64 : t);
            } else if (plain) {
                Require(*s.expr, Check(*s.expr, t), t);
                Consume(*s.expr, true);
                if (SeesText(t)) {  // round E5, the view rule: the place now looks into what the value looks into
                    std::vector<int> roots;
                    ViewRoots(*s.expr, roots);
                    bool shared = false;
                    int root = TargetRoot(target, shared);
                    KeepView(roots, root, shared, *s.expr, "`" + PlaceText(target) + "`");
                }
                if (ContainsGuard(t) && target.kind == ExprKind::Name && target.var >= 0 && target.global < 0) {
                    std::vector<int> roots;  // UH-3: the Guard now holds the lock of this Mutex
                    GuardRoots(*s.expr, roots);
                    fn->vars[static_cast<std::size_t>(target.var)].guardOf = roots;
                }
            } else if (s.kind == StmtKind::Assign && (s.op == "+=" || s.op == "-=") && IsEvent(t)) {
                EventAssign(s);  // `x.Died += f` subscribes, `-= f` unsubscribes (design note 73)
                return;
            } else if (t->kind == Type::Kind::Struct && !WrapOpName(s.op.substr(0, s.op.size() - 1))) {
                // `a += b` on a struct: `a = a + b` (the operator's method, section 29)
                auto sum = std::make_unique<Expr>(MakeNode(ExprKind::Binary, s.opLine, s.opCol));
                sum->op = s.op.substr(0, s.op.size() - 1);
                sum->kids.push_back(CloneExpr(&target));
                sum->kids.push_back(std::move(s.expr));
                s.expr = std::move(sum);
                s.op = "=";
                Require(*s.expr, Check(*s.expr, t), t);
                Consume(*s.expr, true);
            } else {
                std::string op = s.op.substr(0, s.op.size() - 1);  // `+=` gives `+`, `+%=` gives `+%`
                if (WrapOpName(op) && !t->IsInt())
                    FailAt("OS2012", target, "`" + s.op + "` wraps whole numbers, found " + t->name);
                if (t->kind == Type::Kind::Ptr && (op == "+" || op == "-")) {
                    NotThroughVoid(t, s.opLine, s.opCol, "pointer arithmetic");
                    NeedUnsafe(s.line, s.col, "pointer arithmetic");
                    const Type* rt = Check(*s.expr, nullptr);
                    if (!rt->IsInt()) FailAt("OS2002", *s.expr, "expected an integer, found " + rt->name);
                } else if (op == "<<" || op == ">>") {
                    // `a <<= n` (design note 116): the count is any integer, with the checks of `a << n`
                    if (!t->IsInt()) FailAt("OS2012", target, "`" + s.op + "` needs an integer, found " + t->name);
                    const Type* rt = Check(*s.expr, nullptr);
                    if (!rt->IsInt()) FailAt("OS2002", *s.expr, "expected an integer, found " + rt->name);
                    if (s.expr->isConst && (s.expr->value < 0 || s.expr->value >= t->size * 8))
                        FailAt("OS2015", *s.expr, "shift by " + Dec(s.expr->value) + " is past the width of " + t->name);
                } else {
                    bool floatOk = t->IsFloat() && op != "%" && op != "&" && op != "|" && op != "^";
                    if (!t->IsInt() && !floatOk) FailAt("OS2012", target, "`" + s.op + "` needs an integer, found " + t->name);
                    Require(*s.expr, Check(*s.expr, t), t);
                    if ((op == "/" || op == "%") && t->IsInt() && s.expr->isConst && s.expr->value == 0)
                        FailAt("OS2015", *s.expr, "division by zero");
                }
            }
            if (s.expr && target.kind != ExprKind::Name) ClassLendCheck(target, *s.expr);
            ChangedPlace(target, changedRoot, s.line, s.col);
            if (target.kind == ExprKind::Name) MarkSet(target.var);
            if (plain && fn == ctorFn_ && target.kind == ExprKind::Field && target.kids[0]->kind == ExprKind::Name &&
                target.kids[0]->text == "this" && target.kids[0]->qual.empty()) {
                auto cf = ctorFields_.find(target.text);
                if (cf != ctorFields_.end() && !IsSet(cf->second)) {  // the first `=` on some path (CtorFieldsBegin)
                    s.fieldSetVar = cf->second;
                    MarkSet(cf->second);
                }
            }
            return;
        }
        case StmtKind::ExprStmt:
            if (s.expr->kind == ExprKind::Call && s.expr->op == "emit") {  // `emit x.Died(5)` (design note 73)
                Emit(s);
                return;
            }
            if (InterpAppendStmt(s)) return;  // `s.Append($"..")`: the pieces straight into s (round E5)
            if (s.expr->kind != ExprKind::Call && s.expr->kind != ExprKind::Await && !(s.expr->kind == ExprKind::IfExpr && s.expr->op == "?.")) {
                // a lone word that is a misspelt keyword (`retun`, `brek`): say which (step 13)
                if (s.expr->kind == ExprKind::Name)
                    FailMeant("OS2013", s.line, s.col, "this statement does nothing", s.expr->text,
                              {"return", "break", "continue"});
                Fail("OS2013", s.line, s.col, "this statement does nothing");
            }
            Check(*s.expr, nullptr);
            Consume(*s.expr, false);
            if (s.expr->builtin == kPanic) flow.dead = true;  // the program ends there
            UnusedResult(*s.expr);
            return;
        case StmtKind::If: {
            // `if (x is Circle c)`, `if (x is Has(v) && v > 0)`: the names are in the `then` part only
            bool binds = TestsWithIs(*s.expr);
            if (binds) {
                scopes.emplace_back();
                CondChain(*s.expr);
            } else {
                Condition(*s.expr);
            }
            Flow before = flow;
            Scoped(*s.thenS);
            if (binds) scopes.pop_back();
            Flow afterThen = flow;
            flow = before;
            if (s.elseS) Scoped(*s.elseS);
            flow = Merge(afterThen, flow);
            return;
        }
        case StmtKind::While: {
            // `while (x is Has(v))`: v is in the body only (round E1, X13)
            ViewLoop viewLoop(*this);
            bool binds = TestsWithIs(*s.expr);
            std::size_t outer = fn->vars.size();  // the names the condition gives are set again by each test
            if (binds) {
                scopes.emplace_back();
                CondChain(*s.expr);
            } else {
                Condition(*s.expr);
            }
            Flow before = flow;
            loops.emplace_back();
            NameLoop(s);
            Scoped(*s.loop);
            if (binds) scopes.pop_back();
            LoopCtx ctx = std::move(loops.back());
            loops.pop_back();
            for (const Flow& c : ctx.continues) flow = Merge(flow, c);
            LoopMoves(before, flow, outer);
            ViewLoopEnd(before, flow, outer, s);
            flow = before;
            // `while (true)` is only left by `break` or `return`.
            if (s.expr->isConst && s.expr->value != 0) flow.dead = true;
            for (const Flow& b : ctx.breaks) flow = Merge(flow, b);
            return;
        }
        case StmtKind::DoWhile: {
            // The body runs at least once, so what it sets is set after the loop; `continue` goes to the condition.
            ViewLoop viewLoop(*this);
            Flow before = flow;
            std::size_t outer = fn->vars.size();
            loops.emplace_back();
            NameLoop(s);
            Scoped(*s.loop);
            LoopCtx ctx = std::move(loops.back());
            loops.pop_back();
            for (const Flow& c : ctx.continues) flow = Merge(flow, c);
            Condition(*s.expr);
            LoopMoves(before, flow, outer);
            ViewLoopEnd(before, flow, outer, s);
            if (s.expr->isConst && s.expr->value != 0) flow.dead = true;
            for (const Flow& b : ctx.breaks) flow = Merge(flow, b);
            return;
        }
        case StmtKind::For: {
            scopes.emplace_back();
            if (s.init) Statement(*s.init);
            // `for i in a..b` (round E6): i is read only in the body (the step alone moves it)
            VarInfo* rangeVar = s.rangeVar && s.init && s.init->var >= 0 ? &fn->vars[static_cast<std::size_t>(s.init->var)] : nullptr;
            const std::size_t rangeIdx = rangeVar ? static_cast<std::size_t>(s.init->var) : 0;
            if (rangeVar) rangeVar->readOnly = true;
            ViewLoop viewLoop(*this);
            if (s.expr) Condition(*s.expr);
            bool forever = !s.expr || (s.expr->isConst && s.expr->value != 0);
            Flow before = flow;
            std::size_t outer = fn->vars.size();
            loops.emplace_back();
            NameLoop(s);
            Scoped(*s.loop);
            LoopCtx ctx = std::move(loops.back());
            loops.pop_back();
            // The step runs after the body and after every `continue`.
            for (const Flow& c : ctx.continues) flow = Merge(flow, c);
            if (rangeVar) fn->vars[rangeIdx].readOnly = false;
            if (s.step) Statement(*s.step);
            if (rangeVar) fn->vars[rangeIdx].readOnly = true;
            LoopMoves(before, flow, outer);
            ViewLoopEnd(before, flow, outer, s);
            flow = before;
            if (forever) flow.dead = true;
            for (const Flow& b : ctx.breaks) flow = Merge(flow, b);
            scopes.pop_back();
            return;
        }
        case StmtKind::ForEach: {
            if (s.expr->kind == ExprKind::Range) {  // `for i in a..b`, `foreach (i in a..b)` (round E6)
                RangeLoop(s);
                return;
            }
            if (QueryLoop(s)) return;  // `foreach (x in xs.Keep(..))`: one loop (round E6, X9)
            const Type* ct = Check(*s.expr, nullptr);
            const bool dyn = IsDynamic(ct);
            if (dyn) {  // the items of a dynamic list or the values of a map, in order (design note 62)
                s.dynItems = DynamicMethod(ct, "LoopItems", *s.expr);
                s.dynCount = DynamicMethod(ct, "Count", *s.expr);
            } else if (ct->kind == Type::Kind::Struct && !ct->isClass &&
                       P.structs[static_cast<std::size_t>(ct->structId)].methods.count("Next")) {
                ForEachNext(s, ct);  // a walk with Next() (round E5)
                return;
            } else if (IsTextString(ct)) {  // a string: its characters, through its view (round E5)
                auto view = std::make_unique<Expr>(MakeNode(ExprKind::Call, s.expr->line, s.expr->col));
                s.expr->prechecked = true;
                s.expr->ty = ct;
                ToMethodCall(*view, std::move(s.expr), "AsStr", {});
                s.expr = std::move(view);
                Statement(s);
                return;
            } else if (CollectionKind(ct)) {  // round E6: okay.collections' List (its items) and Map (key and value)
                s.collKind = CollectionKind(ct);
                if (s.collKind == 2 && s.idxName.empty())
                    Fail("OS2163", s.nameLine, s.nameCol, "a Map gives a key and a value: write `foreach (key, value in " +
                                                              std::string(s.expr->kind == ExprKind::Name ? s.expr->text : "map") + ")`");
            } else if (ct != strT && ct->kind != Type::Kind::Array && ct->kind != Type::Kind::Slice)
                FailAt("OS2012", *s.expr, "`foreach` needs an array, a slice, a string_view, a string, a List, a Map, a "
                                          "dynamic or a struct with Next() (such as text.Split), found " + ct->name);
            if (s.byRef) {  // `foreach (ref x in xs)` (round E6, X21): x is each item in place, to change
                if (dyn || ct == strT || IsTextString(ct))
                    FailAt("OS2161", *s.expr, "`foreach (ref ..)` changes items in place: it walks a List, a Map, an array "
                                              "or a slice, found " + ct->name);
                if (ct->readOnly)
                    FailAt("OS2019", *s.expr, "`foreach (ref ..)` changes items in place, and the items of a `" + ct->name +
                                                  "` are only read: leave `ref` out");
                if (ct->kind != Type::Kind::Slice && !IsTemporary(*s.expr)) {
                    int root = Changeable(*s.expr);
                    if (root >= 0 && s.expr->kind == ExprKind::Name) fn->vars[static_cast<std::size_t>(root)].addrTaken = true;
                    ChangedPlace(*s.expr, root, s.expr->line, s.expr->col);
                }
            }
            Consume(*s.expr, false);
            // The dynamic being walked cannot change inside the loop (its items would move): its variable is frozen.
            int frozen = -1;
            if (dyn || s.collKind) {  // a List or Map walked in place cannot change in the loop either (round E6)
                const Expr* root = s.expr.get();
                while (true) {
                    if (root->kind == ExprKind::Field && !root->kids.empty()) root = root->kids[0].get();
                    else if (root->kind == ExprKind::Call && root->fromIndex) root = root->kids[0]->kids[0].get();
                    else if (root->kind == ExprKind::Index && root->kids[0]->ty && root->kids[0]->ty->kind == Type::Kind::Array)
                        root = root->kids[0].get();
                    else break;
                }
                if (root->kind == ExprKind::Name && root->var >= 0 && fn->vars[static_cast<std::size_t>(root->var)].frozenAt == 0) {
                    frozen = root->var;
                    fn->vars[static_cast<std::size_t>(frozen)].frozenAt = s.line;
                }
            }
            ViewLoop viewLoop(*this);
            if (ct == strT || ct->kind == Type::Kind::Slice) {  // round E5: the loop walks a view; what it looks into
                std::vector<int> roots;                          // cannot change inside the loop
                ViewRoots(*s.expr, roots);
                if (!roots.empty()) {
                    int each = NewVar("$each" + std::to_string(++interpCount_), strT, s.line, true, s.col);
                    MarkSet(each);
                    KeepView(roots, each, false, *s.expr, "`foreach`");
                    viewLoops_.back().insert(each);
                }
            }
            std::size_t outer = fn->vars.size();
            scopes.emplace_back();
            if (!s.idxName.empty()) {
                CheckNewName(s.idxName, s.idxLine, s.idxCol);
                const Type* it = s.collKind == 2 ? CollectionArg(ct, 0) : u64;  // a Map's key
                s.idxVar = NewVar(s.idxName, it, s.idxLine, true);
                if (s.collKind == 2) fn->vars[static_cast<std::size_t>(s.idxVar)].borrowed = true;
                MarkSet(s.idxVar);
            }
            CheckNewName(s.name, s.nameLine, s.nameCol);
            if (s.name == s.idxName)
                Fail("OS2004", s.nameLine, s.nameCol, "`" + s.name + "` is already defined (line " +
                                                          std::to_string(s.idxLine) + ")");
            const Type* itemT = ct == strT ? charT : dyn ? ct : s.collKind == 1 ? CollectionArg(ct, 0)
                                : s.collKind == 2 ? CollectionArg(ct, 1) : ct->elem;  // a str: its chars, decoded from UTF-8
            s.var = NewVar(s.name, itemT, s.nameLine, true);
            if (s.byRef) {
                fn->vars[static_cast<std::size_t>(s.var)].isRef = true;
                fn->vars[static_cast<std::size_t>(s.var)].readOnly = false;
            }
            fn->vars[static_cast<std::size_t>(s.var)].borrowed = true;
            MarkSet(s.var);
            Flow before = flow;
            loops.emplace_back();
            NameLoop(s);
            Scoped(*s.loop);
            LoopCtx ctx = std::move(loops.back());
            loops.pop_back();
            for (const Flow& c : ctx.continues) flow = Merge(flow, c);
            LoopMoves(before, flow, outer);
            ViewLoopEnd(before, flow, fn->vars.size(), s);
            flow = before;
            for (const Flow& b : ctx.breaks) flow = Merge(flow, b);
            scopes.pop_back();
            if (frozen >= 0) fn->vars[static_cast<std::size_t>(frozen)].frozenAt = 0;
            return;
        }
        case StmtKind::ConstAssert:
            ConstAssert(*s.expr, s.name);
            s.kind = StmtKind::Block;  // nothing is left of it in the program
            s.expr.reset();
            return;
        case StmtKind::Break:
        case StmtKind::Continue: {
            bool isBreak = s.kind == StmtKind::Break;
            int at = -1;
            for (std::size_t i = loops.size(); i-- > 0;) {
                if (!s.label.empty() ? loops[i].label == s.label : (isBreak || !loops[i].isSwitch)) {
                    at = static_cast<int>(i);
                    break;
                }
            }
            if (at < 0 && !s.label.empty()) {
                // design note 116.2: the name must be of a loop this statement is in (a loop outside a lambda or a
                // `defer` around the statement does not count: the code cannot leave those that way)
                const std::string word = isBreak ? "break" : "continue";
                if (deferDepth_ > 0) LeaveDefer(s.line, s.col, "`" + word + " " + s.label + "` would leave the `defer`");
                Fail("OS2260", s.labelLine, s.labelCol,
                     "no loop around this `" + word + "` is named `" + s.label + "` (a loop is named with `" + s.label +
                         ": for ..` before it)");
            }
            if (at < 0 && deferDepth_ > 0) LeaveDefer(s.line, s.col, isBreak ? "`break` would leave the `defer`" : "`continue` would leave the `defer`");
            if (at < 0)
                Fail("OS2024", s.line, s.col,
                     isBreak ? "`break` is only allowed inside a loop or a switch" : "`continue` is only allowed inside a loop");
            (isBreak ? loops[static_cast<std::size_t>(at)].breaks : loops[static_cast<std::size_t>(at)].continues).push_back(flow);
            flow.dead = true;
            return;
        }
        case StmtKind::Switch: {
            const Type* st = Check(*s.expr, nullptr);
            if (!st->IsInt() && !st->IsChar() && !st->IsPlainEnum())
                FailAt("OS2012", *s.expr, "`switch` needs an integer, a char or a plain enum, found " + st->name);
            Flow before = flow;
            std::vector<Flow> ends;
            std::map<std::string, int> seen;
            bool hasDefault = false;
            loops.emplace_back();
            loops.back().isSwitch = true;
            for (std::size_t i = 0; i < s.body.size(); ++i) {
                if (s.caseValues[i].empty()) {
                    if (hasDefault) Fail("OS2025", s.caseLines[i], s.caseCols[i], "this switch already has a `default`");
                    hasDefault = true;
                }
                for (auto& vp : s.caseValues[i]) {
                    Expr& v = *vp;
                    Require(v, Check(v, st), st);
                    if (!v.isConst) FailAt("OS2020", v, "a `case` value is known while compiling: a number or a `const`");
                    std::string key = Dec(v.value);
                    auto dup = seen.find(key);
                    if (dup != seen.end())
                        FailAt("OS2025", v, "the case " + key + " is already used (line " + std::to_string(dup->second) + ")");
                    seen[key] = v.line;
                }
                if (s.body[i]->body.empty())
                    Fail("OS2026", s.caseLines[i], s.caseCols[i],
                         "this case has no statements (cases do not fall through: write `case 1, 2:` to share one, or `{}` to do nothing)");
                flow = before;
                Scoped(*s.body[i]);
                ends.push_back(flow);
            }
            LoopCtx ctx = std::move(loops.back());
            loops.pop_back();
            flow = before;
            if (hasDefault) flow.dead = true;  // every value has a case: only the cases and `break` leave the switch
            for (const Flow& e : ends) flow = Merge(flow, e);
            for (const Flow& b : ctx.breaks) flow = Merge(flow, b);
            return;
        }
        case StmtKind::Match: {
            MatchStmt(s);
            return;
        }
        case StmtKind::Throw: {  // design note 35
            if (deferDepth_ > 0 && tries.empty()) LeaveDefer(s.line, s.col, "`throw` would leave the `defer`");
            const bool several = !tries.empty() && tries.back().errors.size() > 1;
            const Type* want = !tries.empty() ? tries.back().error : fn ? fn->error : nullptr;
            const Type* et = Check(*s.expr, several ? nullptr : want);
            if (!want && TakesTopLevelError()) ErrorType(et, s.expr->line, s.expr->col);
            if (several) want = TryWant(et);  // the clause of its type, or OS2092 below (PassError)
            if (want && (!several || want == et)) Require(*s.expr, et, want);
            if (fn && s.expr->ty && SeesText(s.expr->ty)) ReturnView(*s.expr, true, !tries.empty());   // design note 194
            Consume(*s.expr, true);
            PassError(et, s.line, s.col, "`throw`");
            flow.dead = true;
            return;
        }
        case StmtKind::TryCatch: {
            const Type* et = Resolve(*s.declType, *mod);
            ErrorType(et, s.declType->line, s.declType->col);
            TryCtx open{et, {}, {et}, {}};
            // more clauses, `catch (A a) { } catch (B b) { }` (design note 211): one per error type
            for (auto& c : s.body) {
                const Type* ct = Resolve(*c->declType, *mod);
                ErrorType(ct, c->declType->line, c->declType->col);
                for (const Type* seen : open.errors)
                    if (seen == ct)
                        Fail("OS2004", c->declType->line, c->declType->col,
                             "this `try` already has a `catch` for " + ct->name + ": one clause per error type");
                open.errors.push_back(ct);
            }
            tries.push_back(std::move(open));
            const int failsBefore = failCount_;
            Scoped(*s.thenS);
            TryCtx ctx = std::move(tries.back());
            tries.pop_back();
            // design note 117: a statement of the block failed, and it may have been the one that can fail
            const bool recovered = failCount_ != failsBefore;
            Flow afterTry = flow;
            Flow end = afterTry;
            for (std::size_t k = 0; k < ctx.errors.size(); ++k) {
                Stmt& clause = k == 0 ? s : *s.body[k - 1];
                const Type* ct = ctx.errors[k];
                bool any = false;
                Flow in;
                for (std::size_t i = 0; i < ctx.fails.size(); ++i) {
                    if (i < ctx.failTypes.size() && ctx.failTypes[i] != ct) continue;
                    in = any ? Merge(in, ctx.fails[i]) : ctx.fails[i];
                    any = true;
                }
                if (!any && recovered) { in = afterTry; any = true; }
                if (!any)
                    Fail("OS2094", clause.line, clause.col, "nothing in this `try` block can fail with " + ct->name +
                                                                " (no `try` call or `throw` in it)");
                flow = in;
                scopes.emplace_back();
                CheckNewName(clause.name, clause.nameLine, clause.nameCol);
                clause.var = NewVar(clause.name, ct, clause.nameLine, false);
                MarkSet(clause.var);
                Scoped(*clause.elseS);
                scopes.pop_back();
                end = Merge(end, flow);
            }
            flow = end;
            return;
        }
        case StmtKind::Return: {
            if (deferDepth_ > 0) LeaveDefer(s.line, s.col, "`return` would leave the `defer`");
            if (s.op == "=>" && s.expr && fn->result == voidT) {  // `(..) => f(x)` where nothing is returned
                s.kind = StmtKind::ExprStmt;
                Statement(s);
                return;
            }
            if (!fn->result) {  // a lambda with no known result type: its first `return` says it
                if (!s.expr) {
                    fn->result = voidT;
                } else {
                    const Type* rt = Check(*s.expr, nullptr);
                    if (rt == voidT && s.op == "=>") {
                        fn->result = voidT;
                        s.kind = StmtKind::ExprStmt;
                        Consume(*s.expr, false);
                        return;
                    }
                    if (rt == voidT) FailAt("OS2002", *s.expr, "expected a value, found void");
                    fn->result = rt;
                    s.expr->prechecked = true;
                }
            }
            if (fn->result == voidT) {
                if (s.expr)
                    FailAt("OS2017", *s.expr, "`" + fn->name + "` returns nothing: `return` takes no value here");
            } else {
                if (!s.expr) Fail("OS2017", s.line, s.col, "`" + fn->name + "` must return " + A(fn->result->name));
                const Type* rt = Check(*s.expr, fn->result);
                if (fn->refResult) {
                    if (rt != fn->result)
                        FailAt("OS2002", *s.expr, "expected " + fn->result->name + ", found " + rt->name +
                                                      " (a `ref` result is a place of exactly the result's type)");
                    RefResultPlace(*s.expr, *s.expr);
                } else {
                    if (fn->decl && fn->decl->generated && rt != fn->result && !(s.expr->isConst && rt->IsInt()))
                        FailAt("OS2014", *s.expr, "a top-level `return` gives the exit code: an int, found " + rt->name);
                    Require(*s.expr, rt, fn->result);
                    if (SeesText(fn->result)) ReturnView(*s.expr);  // round E5, the view rule
                    returning_ = true;  // a class reference in a local moves out instead of being counted (design note 38)
                    Consume(*s.expr, true);
                    returning_ = false;
                }
            }
            if (fn == ctorFn_) CtorFieldsSetCheck(s.line, s.col, "can return here");
            flow.dead = true;
            return;
        }
        }
    }

    void Condition(Expr& e) {
        Require(e, Check(e, boolT), boolT);
        Consume(e, false);
    }

    // ---- match (design note 1.4, 2.1: "`match` must cover every case")
    // An arm covers a case fully when its pattern takes every value of it (names and `_` for all its data) and it has
    // no `if`. Coverage is per case of an enum; for other types (integers, char, bool, str) only `_` or a name covers
    // everything (bool: `true` and `false` together).
    static std::string PatternCase(const std::string& name) {
        std::size_t dot = name.rfind('.');
        return dot == std::string::npos ? name : name.substr(dot + 1);
    }
    bool Irrefutable(const Pattern& p) const {
        return p.kind == Pattern::Kind::Wild || p.kind == Pattern::Kind::Bind;
    }
    void MatchStmt(Stmt& s) {
        MatchCore(s, *s.expr, [&](std::size_t, MatchArm& arm) { Scoped(*arm.body); });
    }
    // The arms of a `match` statement, or of a `match` used as a value (round E1): `body` checks arm i's statement or
    // value, with its pattern's names in scope.
    template <class Body>
    void MatchCore(Stmt& s, Expr& subject, Body body) {
        const Type* st = Check(subject, nullptr);
        Consume(subject, false);
        bool isEnum = st->kind == Type::Kind::Enum;
        if (!isEnum && !st->IsInt() && !st->IsChar() && st != boolT && st != strT)
            FailAt("OS2012", subject, "`match` needs an enum, an integer, a char, a bool or a string_view, found " + st->name);
        const EnumInfo* en = isEnum ? &P.enums[static_cast<std::size_t>(st->enumId)] : nullptr;
        std::vector<char> covered(en ? en->variants.size() : 0, 0);
        bool all = false;
        bool seenTrue = false, seenFalse = false;
        std::set<std::string> literals;
        std::vector<std::pair<i128, i128>> ranges;  // the ranges of the arms above (both ends included)
        Flow before = flow;
        std::vector<Flow> ends;
        const int root = RootVar(&subject);
        std::vector<int> subjectViews;  // round E5, the view rule: the names the arms give look into what it looks into
        if (SeesText(st)) {
            ViewRoots(subject, subjectViews);
            if (root >= 0) AddRoot(subjectViews, root);
        }
        for (std::size_t ai = 0; ai < s.arms.size(); ++ai) {
            MatchArm& arm = s.arms[ai];
            Pattern& p = arm.pattern;
            if (isEnum && p.kind == Pattern::Kind::Bind && VariantIndex(*en, p.name) >= 0) p.kind = Pattern::Kind::Variant;
            if (all) Fail("OS2051", p.line, p.col, "this arm is never reached: an arm above already takes every value");
            flow = before;
            scopes.emplace_back();
            bindRoot_ = root;
            bindViews_ = subjectViews;
            BindPattern(p, st, true);
            bindRoot_ = -1;
            bindViews_.clear();
            if (p.kind == Pattern::Kind::Variant && covered[static_cast<std::size_t>(p.variant)])
                Fail("OS2051", p.line, p.col, "this arm is never reached: an arm above already takes every " + en->name +
                                                  "." + en->variants[static_cast<std::size_t>(p.variant)].name);
            if (p.kind == Pattern::Kind::Literal) {
                std::string key = st == strT ? "s" + p.literal->text : Dec(p.literal->value);
                if (!literals.insert(key).second)
                    Fail("OS2051", p.line, p.col, "this arm is never reached: an arm above has the same value");
                if (st != strT)
                    for (const auto& r : ranges)
                        if (p.literal->value >= r.first && p.literal->value <= r.second)
                            Fail("OS2051", p.line, p.col, "this arm is never reached: a range above takes this value");
            }
            if (p.kind == Pattern::Kind::Range) {
                const i128 lo = p.literal->value, hi = p.high->value - (p.inclusive ? 0 : 1);
                for (const auto& r : ranges)
                    if (lo >= r.first && hi <= r.second)
                        Fail("OS2051", p.line, p.col, "this arm is never reached: a range above takes all of these values");
                if (!arm.guard) ranges.emplace_back(lo, hi);
            }
            if (arm.guard) Condition(*arm.guard);
            body(ai, arm);
            ends.push_back(flow);
            scopes.pop_back();
            if (arm.guard) continue;
            if (Irrefutable(p)) all = true;
            if (p.kind == Pattern::Kind::Variant) {
                bool full = true;
                for (const Pattern& sub : p.subs) full = full && Irrefutable(sub);
                if (full) covered[static_cast<std::size_t>(p.variant)] = 1;
            }
            if (st == boolT && p.kind == Pattern::Kind::Literal) (p.literal->value ? seenTrue : seenFalse) = true;
        }
        if (st == boolT && seenTrue && seenFalse) all = true;
        if (!all) {
            std::string missing;
            if (en) {
                // a case is covered when the arms for it (without `if`) take every combination of its values
                int n = 0;
                for (std::size_t i = 0; i < covered.size(); ++i) {
                    if (covered[i]) continue;
                    std::vector<std::vector<const Pattern*>> rows;
                    for (const MatchArm& arm : s.arms) {
                        if (arm.guard || arm.pattern.kind != Pattern::Kind::Variant ||
                            arm.pattern.variant != static_cast<int>(i))
                            continue;
                        std::vector<const Pattern*> row;
                        for (const Pattern& sub : arm.pattern.subs) row.push_back(&sub);
                        rows.push_back(row);
                    }
                    std::vector<const Type*> types;
                    for (const FieldInfo& f : en->variants[i].fields) types.push_back(f.type);
                    if (!rows.empty() && Covers(rows, types, 0)) continue;
                    missing += (n++ ? ", " : "") + en->name + "." + en->variants[i].name;
                }
                if (missing.empty()) all = true;
            } else {
                missing = st == boolT ? (seenTrue ? "false" : "true") : "every other value (add `_ =>`)";
            }
            if (!all) Fail("OS2050", s.line, s.col, "this `match` does not cover " + missing);
        }
        (void)ranges;
        flow = before;
        flow.dead = true;  // every value has an arm: only the arms leave the match
        for (const Flow& f : ends) flow = Merge(flow, f);
    }
    // Do the rows of patterns (one per arm, one pattern per column) take every combination of values of `types`,
    // from column `col` on? Bools and enums are split into their values or cases; other types (numbers, chars,
    // strs) are only covered by a name or `_`.
    bool Covers(const std::vector<std::vector<const Pattern*>>& rows, const std::vector<const Type*>& types, std::size_t col) {
        if (rows.empty()) return false;
        if (col == types.size()) return true;
        const Type* t = types[col];
        std::vector<std::vector<const Pattern*>> rest;
        auto keep = [&](bool (*fits)(const Pattern&, const void*), const void* what) {
            std::vector<std::vector<const Pattern*>> out;
            for (const auto& r : rows)
                if (Irrefutable(*r[col]) || fits(*r[col], what)) out.push_back(r);
            return out;
        };
        if (t == boolT) {
            for (int b = 0; b < 2; ++b) {
                auto sub = keep([](const Pattern& p, const void* w) {
                    return p.kind == Pattern::Kind::Literal && p.literal->value == *static_cast<const int*>(w);
                }, &b);
                if (!Covers(sub, types, col + 1)) return false;
            }
            return true;
        }
        if (t->kind == Type::Kind::Enum) {
            const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
            for (std::size_t v = 0; v < en.variants.size(); ++v) {
                // rows for case v: its sub-patterns go in as new columns in front of the rest
                std::vector<std::vector<const Pattern*>> sub;
                std::vector<const Type*> subTypes;
                for (const FieldInfo& f : en.variants[v].fields) subTypes.push_back(f.type);
                for (std::size_t k = col + 1; k < types.size(); ++k) subTypes.push_back(types[k]);
                static const Pattern wild;
                for (const auto& r : rows) {
                    const Pattern& p = *r[col];
                    std::vector<const Pattern*> nr;
                    if (Irrefutable(p)) {
                        for (std::size_t k = 0; k < en.variants[v].fields.size(); ++k) nr.push_back(&wild);
                    } else if (p.kind == Pattern::Kind::Variant && p.variant == static_cast<int>(v)) {
                        for (const Pattern& q : p.subs) nr.push_back(&q);
                    } else {
                        continue;
                    }
                    for (std::size_t k = col + 1; k < r.size(); ++k) nr.push_back(r[k]);
                    sub.push_back(nr);
                }
                if (!Covers(sub, subTypes, 0)) return false;
            }
            return true;
        }
        for (const auto& r : rows)
            if (Irrefutable(*r[col])) rest.push_back(r);
        return Covers(rest, types, col + 1);
    }

    // Check pattern `p` against a value of type `t` and declare the names it binds (read-only; they borrow the value).
    void BindPattern(Pattern& p, const Type* t, bool top) {
        switch (p.kind) {
        case Pattern::Kind::Wild: return;
        case Pattern::Kind::Bind: {
            if (t->kind == Type::Kind::Enum && VariantIndex(P.enums[static_cast<std::size_t>(t->enumId)], p.name) >= 0) {
                p.kind = Pattern::Kind::Variant;
                BindPattern(p, t, top);
                return;
            }
            CheckNewName(p.name, p.line, p.col);
            p.var = NewVar(p.name, t, p.line, true);
            VarInfo& v = fn->vars[static_cast<std::size_t>(p.var)];
            v.borrowed = true;
            v.isRef = t->IsAggregate();
            if (v.isRef) v.lentFrom = bindRoot_;
            if (SeesText(t))
                for (int r : bindViews_)
                    if (r != p.var) AddRoot(fn->vars[static_cast<std::size_t>(p.var)].viewRoots, r);
            MarkSet(p.var);
            return;
        }
        case Pattern::Kind::Literal: {
            Expr& lit = *p.literal;
            const Type* lt = Check(lit, t);
            if (lt != t && !(t->IsInt() && lt->IsInt())) FailAt("OS2052", lit, "this pattern is " + A(lt->name) + ", the value is " + A(t->name));
            Require(lit, lt, t);
            if (!lit.isConst && lit.kind != ExprKind::Str) FailAt("OS2052", lit, "a pattern's value is known while compiling");
            if (t->kind == Type::Kind::Enum || (t->IsAggregate() && t != strT))
                FailAt("OS2052", lit, "" + A(t->name) + " is matched with its cases, not a literal");
            return;
        }
        case Pattern::Kind::Range: {  // round E1 (X6): `'a'..='z'`, `0..10` on a whole number or a char
            if (!t->IsInt() && !t->IsChar())
                FailAt("OS2052", *p.literal, "a range pattern takes a whole number or a char, the value is " + A(t->name));
            for (Expr* end : {p.literal.get(), p.high.get()}) {
                const Type* et = Check(*end, t);
                if (et != t && !(t->IsInt() && et->IsInt()))
                    FailAt("OS2052", *end, "this end of the range is " + A(et->name) + ", the value is " + A(t->name));
                Require(*end, et, t);
                if (!end->isConst) FailAt("OS2052", *end, "the ends of a range are known while compiling");
            }
            if (p.high->value < p.literal->value || (!p.inclusive && p.high->value == p.literal->value))
                FailAt("OS2052", *p.literal, "this range has no values (its low end is above its high end)");
            return;
        }
        case Pattern::Kind::Variant: {
            if (t->kind != Type::Kind::Enum)
                Fail("OS2052", p.line, p.col, "`" + p.name + "` is a case of an enum, but the value is " + A(t->name));
            const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
            std::size_t dot = p.name.rfind('.');
            if (dot != std::string::npos) {
                std::string owner = p.name.substr(0, dot);
                std::size_t d2 = owner.rfind('.');
                std::string plainOwner = d2 == std::string::npos ? owner : owner.substr(d2 + 1);
                std::size_t lt = en.name.find('<');
                if (plainOwner != en.name.substr(0, lt))
                    Fail("OS2052", p.line, p.col, "`" + p.name + "` is not a case of " + en.name);
            }
            int vi = VariantIndex(en, PatternCase(p.name));
            if (vi < 0)
                FailMeant("OS2052", p.line, p.col, en.name + " has no case `" + PatternCase(p.name) + "` (its cases: " + CaseList(en) + ")",
                          PatternCase(p.name), CaseNames(en));
            const VariantInfo& v = en.variants[static_cast<std::size_t>(vi)];
            p.variant = vi;
            if (p.hasParens || !p.subs.empty()) {
                if (v.fields.empty())
                    Fail("OS2052", p.line, p.col, "`" + en.name + "." + v.name + "` carries no values: leave the ( ) out");
                if (p.subs.size() != v.fields.size())
                    Fail("OS2052", p.line, p.col, "`" + en.name + "." + v.name + "` carries " + Plural(v.fields.size(), "value") +
                                                      ", the pattern has " + std::to_string(p.subs.size()));
                for (std::size_t i = 0; i < p.subs.size(); ++i) BindPattern(p.subs[i], v.fields[i].type, false);
            } else if (!v.fields.empty()) {
                // `Number` alone for a case with data: takes any of its values (as `Number(_)` would)
                p.subs.clear();
                for (std::size_t i = 0; i < v.fields.size(); ++i) {
                    Pattern w;
                    w.line = p.line;
                    w.col = p.col;
                    p.subs.push_back(std::move(w));
                }
            }
            return;
        }
        }
        (void)top;
    }

    void NeedUnsafe(int line, int col, const std::string& what) {
        if (unsafeDepth == 0) Fail("OS2009", line, col, what + " needs an `unsafe` block");
    }

    // The left side of an assignment: a variable (not a parameter, a `foreach` item or a constant), a field or an array
    // element of one, *p, p[i], or an element of a slice.
    const Type* Target(Expr& e, bool plain) {
        ToThisField(e);
        if (e.kind == ExprKind::Field && IsModuleAlias(*e.kids[0])) ResolveQualified(e);
        if (e.kind == ExprKind::Name && !e.qual.empty()) {
            if (ScopeOf(e.qual).consts.count(e.text))
                FailAt("OS2022", e, "`" + e.text + "` is a constant: it cannot be changed");
            const Type* qt = Check(e, nullptr);
            if (const Expr* ca = ConstArrayRoot(e)) ConstArrayChanged(*ca, e, "it cannot be changed");
            return qt;
        }
        if (e.kind == ExprKind::Name) {
            int raw = Lookup(e.text);
            if (raw == -1) raw = CaptureNamed(e);
            if (raw <= -2 || (raw == -1 && mod->consts.count(e.text)))
                FailAt("OS2022", e, "`" + e.text + "` is a constant: it cannot be changed");
            if (raw == -1 && ConstParamValue(e.text))  // design note 122
                FailAt("OS2022", e, "`" + e.text + "` is a `const` type parameter (here " + ConstParamValue(e.text)->name +
                                        "): it cannot be changed");
            if (raw >= 0) {
                const VarInfo& vi = fn->vars[static_cast<std::size_t>(raw)];
                ReadOnlyCheck(vi, e.line, e.col);
                if (!plain && !IsSet(raw)) Fail("OS2007", e.line, e.col, "`" + e.text + "` is used before it is set");
                // design note 101: `x = v`, `x += v`, `x++` on a `ref` local write through it into its place, so one
                // whose variable changed since is refused as a read is (before, it wrote where the place had been)
                if (vi.refLocal && vi.lentFrom >= 0 && MovedAt(raw).first)
                    Fail("OS2059", e.line, e.col, "`" + e.text + "` points into `" + fn->vars[static_cast<std::size_t>(vi.lentFrom)].name +
                                                      "`, which was changed, moved or lent on line " + std::to_string(MovedAt(raw).first) +
                                                      ": it cannot be used after that (what it pointed at may be gone)");
                if (vi.lentFrom >= 0)
                    for (auto& reads : pointerLoopReads_) reads.insert(raw);  // used in a loop (LoopMoves)
                e.var = raw;
                e.ty = vi.type;
                return vi.type;
            }
            const Type* gt = Check(e, nullptr);  // a variable of the module, or an unknown name
            if (const Expr* ca = ConstArrayRoot(e)) ConstArrayChanged(*ca, e, "it cannot be changed");
            return gt;
        }
        if (!(e.kind == ExprKind::Field || e.kind == ExprKind::Index || (e.kind == ExprKind::Unary && e.op == "*") ||
              e.kind == ExprKind::Call))
            FailAt("OS2019", e, "this cannot be assigned to");
        const Type* t = Check(e, nullptr);
        if (e.kind == ExprKind::Call && !e.refPlace) FailAt("OS2019", e, "this cannot be assigned to");
        Changeable(e);
        return t;
    }
    // The constant array (design note 82) that the checked expression `e` is, or is an item or field inside, or null.
    const Expr* ConstArrayRoot(const Expr& e) const {
        const Expr* root = &e;
        while ((root->kind == ExprKind::Field && !root->kids.empty() && root->kids[0]->ty &&
                !root->kids[0]->ty->isClass && root->kids[0]->ty->kind != Type::Kind::Ptr) ||
               (root->kind == ExprKind::Index && root->kids[0]->ty && root->kids[0]->ty->kind == Type::Kind::Array))
            root = root->kids[0].get();
        if (root->kind == ExprKind::Name && root->global >= 0 &&
            P.globals[static_cast<std::size_t>(root->global)].decl->constArray)
            return root;
        return nullptr;
    }
    [[noreturn]] void ConstArrayChanged(const Expr& root, const Expr& at, const std::string& how) {
        const GlobalDecl& d = *P.globals[static_cast<std::size_t>(root.global)].decl;
        const std::string& name = d.shownName.empty() ? root.text : d.shownName;   // one inside a function (note 155)
        FailAt("OS2022", at, "`" + name + "` is a constant array: " + how + " (copy it into a variable to change "
                             "the copy: `var t = " + name + "`)");
    }

    // The checked expression `e` names storage that may be changed here: a variable that is not read-only, or a
    // field or array element of one, *p, p[i], or an element of a slice. The root variable's index, or -1.
    int Changeable(const Expr& e) {
        if (e.kind == ExprKind::Index && e.kids[0]->ty == strT) FailAt("OS2019", e, "a string_view cannot be changed: it is read-only");
        const Expr* root = &e;
        for (;;) {
            if (root->kind == ExprKind::Index && root->kids[0]->ty && root->kids[0]->ty->readOnly)
                FailAt("OS2019", e, "the items of a `" + root->kids[0]->ty->name + "` cannot be changed: it is a read-only "
                                    "slice (take `" + root->kids[0]->ty->elem->name + "[]` to change them)");
            if (root->kind == ExprKind::Field) {
                if (root->isLength) FailAt("OS2019", *root, "`length` cannot be changed");
                const Type* bt = root->kids[0]->ty;
                if (bt && bt->isClass) {  // a field of a class object: changeable through any reference (design note 38)
                    if (bt->shareable && !InOwnInit(bt))
                        FailAt("OS2098", *root, "`" + root->text + "` is a field of the shareable class " + bt->name +
                                                    ": it is set by the constructor and then only read, as several threads may read it "
                                                    "at once (keep what changes in an Atomic or a Mutex field)");
                    return -1;
                }
                root = root->kids[0].get();
            } else if (root->kind == ExprKind::Index && root->kids[0]->ty && root->kids[0]->ty->kind == Type::Kind::Array) {
                root = root->kids[0].get();
            } else {
                break;
            }
        }
        if (root->kind == ExprKind::Call && root->refPlace && root->fromIndex &&
            !P.funcs[static_cast<std::size_t>(root->callee)].refChangeable) {
            // `x[i]` where the place is changed: x.At(i) (a `ref this` method) instead of x.Get(i)
            Expr& call = const_cast<Expr&>(*root);
            Expr& recv = *call.kids[0]->kids[0];
            const StructInfo& si = P.structs[static_cast<std::size_t>(recv.ty->structId)];
            const std::string atName = call.kids[0]->text == "GetKey" ? "AtKey" : "At";  // d["key"] (design note 62)
            auto at = si.methods.find(atName);
            if (at == si.methods.end())
                FailAt("OS2006", call, "`[ ]` on " + si.name + " lends its items to be read only (it has no `At` method)");
            FuncInfo& g = P.funcs[static_cast<std::size_t>(at->second)];
            if (!g.refResult || g.modes[0] != ParamMode::Ref || g.decl->params.size() != 1)
                FailAt("OS2065", call, "`" + g.display + "` cannot be the `[ ]` operator for a change: it is written `function At(ref this, I index) -> ref T`");
            if (!IsTemporary(recv)) {
                int r = Changeable(recv);
                if (r >= 0 && recv.kind == ExprKind::Name) fn->vars[static_cast<std::size_t>(r)].addrTaken = true;
                ChangedPlace(recv, r, recv.line, recv.col);
            }
            call.callee = at->second;
            call.thisMode = static_cast<int>(ParamMode::Ref);
            call.kids[0]->text = atName;
            if (g.lazy && !g.used) g.usedAt = Where(call);
            g.used = true;
            return -1;
        }
        if (root->kind == ExprKind::Call && root->refPlace) {
            const FuncInfo& g = P.funcs[static_cast<std::size_t>(root->callee)];
            if (!g.refChangeable)
                FailAt("OS2006", *root, "`" + g.display + "` lends this place to be read only (it has no `ref` parameter)");
            return -1;
        }
        if (!(root->kind == ExprKind::Name || root->kind == ExprKind::Index ||
              (root->kind == ExprKind::Unary && root->op == "*")))
            FailAt("OS2019", e, "this cannot be assigned to");
        if (root->kind == ExprKind::Name && root->var >= 0) {
            ReadOnlyCheck(fn->vars[static_cast<std::size_t>(root->var)], root->line, root->col);
            return root->var;
        }
        if (root->kind == ExprKind::Name && root->isConst)
            FailAt("OS2022", *root, "`" + root->text + "` is a constant: it cannot be changed");
        if (const Expr* ca = ConstArrayRoot(e)) ConstArrayChanged(*ca, e, "its items cannot be changed");
        return -1;
    }
    // The function being checked is the Init (or the starting values) of class t, which sets its fields.
    bool InOwnInit(const Type* t) const {
        const FuncInfo* o = Outermost();
        return o && o->methodOf == t->structId && (o->name == "Init" || o->name == "$init");
    }
    void ReadOnlyCheck(const VarInfo& vi, int line, int col) {
        if (vi.threadShared)
            Fail("OS2171", line, col,
                 "`" + vi.name + "` may be read by other threads at the same time (a lambda given to thread.Gather, "
                 "thread.Each, thread.Scope or Start uses it): it can be read, not changed, while they run (give each "
                 "task's result back through thread.Gather, or keep it in an okay.sync Atomic or Mutex)");
        if (vi.isParam && vi.name == "this" && vi.type->isClass)
            Fail("OS2006", line, col, "`this` refers to the object the method was called on: it cannot be changed (its "
                                      "fields can)");
        if (vi.isParam && vi.mode == ParamMode::Read && vi.name == "this")
            Fail("OS2006", line, col, "this method borrows `this` to read: write `ref this` to change it");
        if (vi.isParam && vi.mode == ParamMode::Read)
            Fail("OS2006", line, col, "`" + vi.name + "` is a parameter: it can be read, not changed (`ref` lends it to be changed)");
        if (vi.ownCopy)
            Fail("OS2006", line, col, "`" + vi.name + "` is the copy an `own` lambda keeps: it can be read, not changed (a "
                                      "lambda without `own` borrows it and can change it)");
        if (vi.readOnly && vi.refLocal)  // round E6
            Fail("OS2006", line, col, "`" + vi.name + "` names a place that can only be read (a `Get`, `[ ]` or a variable "
                                      "this function cannot change): take the place with `At` on a variable it can change");
        if (vi.readOnly)
            Fail("OS2006", line, col, "`" + vi.name + "` is a `foreach` name: it can be read, not changed" +
                                          (vi.isRef ? std::string("") : std::string(" (`foreach (ref x in xs)` changes the items in place)")));
        if (vi.frozenAt)
            Fail("OS2006", line, col, "`" + vi.name + "` is walked by the `foreach` on line " + std::to_string(vi.frozenAt) +
                                      ": it cannot be changed inside that loop (its items would move)");
    }

    // `from` may be used where `to` is wanted: the same type, a widening of a whole number, or an array where a slice
    // of its element type is wanted (the slice looks at the array; nothing is copied).
    void Require(Expr& e, const Type* from, const Type* to) {
        if (from == to) return;
        if (from->plainFn && from->plainFn == to) return;  // round E6: a lambda's own type is laid out as its function type
        if (IsDynamic(to)) {  // a value where a dynamic is wanted becomes one (design note 62)
            ToDynamic(e, from);
            return;
        }
        if (const Type* inner = OptElem(to)) {  // a T where a T? is wanted: Has(it) (round E1, X13)
            if (e.kind != ExprKind::Leave && from != voidT && !OptElem(from)) {
                Require(e, from, inner);
                WrapHas(e, to);
                return;
            }
        }
        if (to->kind == Type::Kind::CFunc && from->kind == Type::Kind::Func)
            FailAt("OS2002", e, "expected " + to->name + ", found " + from->name +
                                    ": only an `export \"C\"` or `extern \"C\"` function has a C address (design note 41)");
        if (from->IsInt() && to->IsInt() && from->isSigned == to->isSigned && from->size <= to->size) return;
        if (from == f32T && to == f64T) {  // float widens to double (exactly); an integer never turns into a float without `as`
            if (e.isConst) {
                e.ty = f64T;
                e.value = static_cast<__int128>(BitsOf(e.fvalue, f64T));
            } else {
                e.convTo = f64T;
            }
            return;
        }
        if (to->kind == Type::Kind::Slice && from->kind == Type::Kind::Array && from->elem == to->elem) {
            if (const Expr* ca = ConstArrayRoot(e); ca && !to->readOnly)
                ConstArrayChanged(*ca, e, "it is lent only as a read-only slice, `const " + to->name +
                                              "` (a slice can change its items)");
            e.toSlice = true;
            return;
        }
        // a slice where a read-only one (`const T[]`, design note 210) is wanted: the same view, now only read
        if (to->kind == Type::Kind::Slice && to->readOnly && from->kind == Type::Kind::Slice && from->elem == to->elem) return;
        if (to == strT && IsTextString(from)) {
            // round E5 (X28, owner default 9): a string where a string_view is wanted is read as its view, `s.AsStr()`;
            // the view rule (ViewRoots) keeps that view from outliving the string or seeing it change
            auto recv = std::make_unique<Expr>(std::move(e));
            recv->prechecked = true;
            recv->ty = from;
            Expr view = MakeNode(ExprKind::Call, recv->line, recv->col);
            view.parens = recv->parens;
            ToMethodCall(view, std::move(recv), "AsStr", {});
            e = std::move(view);
            Check(e, strT);
            return;
        }
        if (to->kind == Type::Kind::Iface && from->kind == Type::Kind::Iface && IfaceIs(from->ifaceId, to->ifaceId))
            return;  // a Solid value is a Shape value as it is: its vtable starts with Shape's methods, in Shape's order
        if (to->kind == Type::Kind::Iface && from->kind == Type::Kind::Iface && IfaceExtends(from->ifaceId, to->ifaceId))
            FailAt("OS2160", e, "a " + from->name + " value can be passed on as its first base only (its table of "
                                "methods starts with that one's): make the " + to->name + " from the struct itself, or list " +
                                to->name + " first after `:`");
        if (to->kind == Type::Kind::Iface && (from->kind == Type::Kind::Struct || from->kind == Type::Kind::Param) &&
            HasIface(from, to->ifaceId)) {  // a struct seen as an interface it implements
            int l = 0, c = 0;
            StartPos(e, l, c);
            NotAsValue(to, l, c);
            e.boxTo = to;
            UseVtable(from, to);
            return;
        }
        if (to->kind == Type::Kind::Iface && BuiltinIface(to->ifaceId))
            FailAt("OS2122", e, "expected " + to->name + ", found " + from->name + ": " + to->name +
                                    " is a constraint only (write a generic, `function F<T: " + to->name + ">(T x)`)");
        if (to->kind == Type::Kind::Iface && (from->kind == Type::Kind::Struct || from->kind == Type::Kind::Param))
            FailAt("OS2062", e, "expected " + to->name + ", found " + from->name + ", which does not implement it" +
                                    (from->kind == Type::Kind::Struct ? " (write `struct " + from->name + " : " + to->name + "`)" : std::string()));
        FailAt("OS2002", e, "expected " + to->name + ", found " + from->name);
    }


    // ---- dynamic values (design note 62). The type `dynamic` is okay.dynamic's struct of that name; the language's forms
    // on it become calls of that module: a value where a dynamic is wanted (FromLong, FromText, ...), `as` both ways,
    // `d[i]` and `d["key"]`, `print(d)` and `foreach`. Operators are its methods (Plus, Equals, Compare, ...), as on any
    // struct; a value on the left of one with a dynamic on the right becomes a dynamic first.
    bool IsDynamic(const Type* t) const {
        if (!t || t->kind != Type::Kind::Struct || t->structId < 0) return false;
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        return si.name == "dynamic" && si.module == "okay.dynamic";
    }
    static Expr IntLit(long long v, int line, int col) {
        Expr n = MakeNode(ExprKind::Int, line, col);
        n.text = std::to_string(v < 0 ? -(v + 1) : v);
        if (v >= 0) return n;
        // -(m) - 1 keeps the smallest long a constant expression of literals that never overflows on the way
        Expr neg = MakeNode(ExprKind::Unary, line, col);
        neg.op = "-";
        neg.kids.push_back(std::make_unique<Expr>(std::move(n)));
        Expr one = MakeNode(ExprKind::Int, line, col);
        one.text = "1";
        Expr sub = MakeNode(ExprKind::Binary, line, col);
        sub.op = "-";
        sub.kids.push_back(std::make_unique<Expr>(std::move(neg)));
        sub.kids.push_back(std::make_unique<Expr>(std::move(one)));
        sub.parens = true;
        return sub;
    }
    // e, checked already as `from`, becomes the call `func(e)` of okay.dynamic, checked.
    void DynamicCall(Expr& e, const Type* from, const std::string& func) {
        auto inner = std::make_unique<Expr>(std::move(e));
        inner->prechecked = true;
        inner->ty = from;
        Expr call = MakeNode(ExprKind::Call, inner->line, inner->col);
        auto callee = std::make_unique<Expr>(MakeNode(ExprKind::Name, inner->line, inner->col));
        callee->text = func;
        callee->qual = "okay.dynamic";
        call.kids.push_back(std::move(callee));
        call.kids.push_back(std::move(inner));
        e = std::move(call);
        Check(e, nullptr);
    }
    // A bool, a whole number, a float, a string_view or a string where a dynamic is wanted: the dynamic that holds it.
    void ToDynamic(Expr& e, const Type* from) {
        const char* func = nullptr;
        if (from == boolT) func = "FromBool";
        else if (from->IsInt()) func = from->isSigned ? "FromLong" : "FromUnsigned";
        else if (from->IsFloat()) func = "FromDouble";
        else if (from == strT) func = "FromText";
        else if (from->kind == Type::Kind::Struct && P.structs[static_cast<std::size_t>(from->structId)].name == "string" &&
                 P.structs[static_cast<std::size_t>(from->structId)].module == "okay.text")
            func = "FromString";
        if (!func)
            FailAt("OS2002", e, "expected dynamic, found " + from->name +
                                    ": a dynamic is made from a bool, a whole number, a float, a string_view or a string "
                                    "(lists and maps: DynamicList(), DynamicMap())");
        DynamicCall(e, from, func);
    }
    // `d as T`: the value inside, checked while running (a panic for another kind, or a number T cannot hold).
    const Type* DynamicCast(Expr& e, const Type* to) {
        Expr& k = *e.kids[0];
        std::string method;
        if (to == boolT) method = "AsBool";
        else if (to == strT) method = "AsString";
        else if (to->IsFloat()) method = "AsDouble";
        else if (to == i64) method = "AsLong";
        else if (to->IsInt()) method = "AsWholeIn";
        else
            Fail("OS2016", e.line, e.col,
                 "cannot convert dynamic to " + to->name + " with `as`: a dynamic converts to a whole number type, float, "
                 "double, bool or string_view (Kind() says what it holds)");
        k.prechecked = true;
        std::unique_ptr<Expr> recv = std::move(e.kids[0]);
        std::vector<std::unique_ptr<Expr>> args;
        if (method == "AsWholeIn") {  // the range of the type: a whole number outside it is a panic
            long long lo = 0, hi = 0x7FFFFFFFFFFFFFFFLL;
            if (to->isSigned) {
                lo = -(1LL << (to->size * 8 - 1));
                hi = (1LL << (to->size * 8 - 1)) - 1;
            } else if (to->size < 8) {
                hi = static_cast<long long>((1ULL << (to->size * 8)) - 1);
            }
            args.push_back(std::make_unique<Expr>(IntLit(lo, e.line, e.col)));
            args.push_back(std::make_unique<Expr>(IntLit(hi, e.line, e.col)));
        }
        Expr call = MakeNode(ExprKind::Call, e.line, e.col);
        ToMethodCall(call, std::move(recv), method, std::move(args));
        if ((method == "AsDouble" && to == f64T) || method == "AsLong" || method == "AsBool" || method == "AsString") {
            e = std::move(call);
            return CheckInner(e, nullptr);
        }
        e.kids[0] = std::make_unique<Expr>(std::move(call));  // then `as` the narrower type
        return Cast(e);
    }
    // `d[i]` (a list item) and `d["key"]` (a map value): Get/At and GetKey/AtKey of okay.dynamic, places to read or
    // change (Changeable picks At and AtKey where the place is changed).
    const Type* DynamicIndex(Expr& e, const Type* want) {
        Expr& ix = *e.kids[1];
        const Type* it = Check(ix, IsLiteralConst(ix) ? i64 : nullptr);
        ix.ty = it;
        ix.prechecked = true;
        std::string method;
        if (it == strT) {
            method = "GetKey";
        } else if (it->kind == Type::Kind::Struct && P.structs[static_cast<std::size_t>(it->structId)].name == "string" &&
                   P.structs[static_cast<std::size_t>(it->structId)].module == "okay.text") {
            method = "GetKey";
            Expr view = MakeNode(ExprKind::Call, ix.line, ix.col);
            ToMethodCall(view, std::move(e.kids[1]), "AsStr", {});
            e.kids[1] = std::make_unique<Expr>(std::move(view));
        } else if (it->IsInt()) {
            method = "Get";
            if (it != i64) {  // any whole number is an index: as a long (a negative one is out of range, a panic)
                Expr cast = MakeNode(ExprKind::Cast, ix.line, ix.col);
                cast.type = std::make_unique<TypeRef>();
                cast.type->name = "long";
                cast.type->line = ix.line;
                cast.type->col = ix.col;
                cast.kids.push_back(std::move(e.kids[1]));
                e.kids[1] = std::make_unique<Expr>(std::move(cast));
            }
        } else {
            FailAt("OS2002", ix, "`[ ]` on a dynamic takes a whole number (an index of a list) or a string_view (a key of a "
                                 "map), found " + it->name);
        }
        return IndexAsMethod(e, method, want);
    }
    // `a[i]` turned into the method call `a.method(i)` and checked as one (a struct's Get/At, or okay.dynamic's).
    const Type* IndexAsMethod(Expr& e, const std::string& method, const Type* want) {
        e.kids[0]->prechecked = true;
        std::unique_ptr<Expr> recv = std::move(e.kids[0]);
        std::vector<std::unique_ptr<Expr>> args;
        args.push_back(std::move(e.kids[1]));
        ToMethodCall(e, std::move(recv), method, std::move(args));
        e.fromIndex = true;
        return CheckInner(e, want);
    }
    // A method of okay.dynamic's struct, marked used (the lowering calls it).
    int DynamicMethod(const Type* dt, const std::string& name, const Expr& at) {
        const StructInfo& si = P.structs[static_cast<std::size_t>(dt->structId)];
        int m = si.methods.at(name);
        FuncInfo& g = P.funcs[static_cast<std::size_t>(m)];
        if (g.lazy && !g.used) g.usedAt = Where(at);
        g.used = true;
        return m;
    }

    // On linux-arm64 and windows-x64 a system call is turned into the target's own (Target.hpp): its number must be
    // known while compiling and the call must exist there.
    void TargetSyscall(const Expr& number, const std::string& callee) {
        const std::string tn = TargetName(target);
        if (!number.isConst)
            FailAt("OS2031", number,
                   "on target " + tn + " the system call number of `" + callee +
                       "` must be known while compiling (a constant of " + kArchModule +
                       "): the compiler turns it into the target's own call");
        const OsCall* c = FindOsCall(static_cast<long long>(number.value));
        if (!c)
            FailAt("OS2031", number,
                   "system call " + Dec(number.value) + " is not one of the calls " + kArchModule +
                       " names, so target " + tn + " has no call to turn it into");
        if (target == native::Target::LinuxArm64 && c->arm64 < 0)
            FailAt("OS2031", number,
                   "system call " + std::string(c->name) + " does not exist on target " + tn + " (" + c->noArm64 + ")");
        // the thread part of the Windows OS layer (WindowsOs.hpp) comes with a program that uses one of its calls
        if (target == native::Target::WindowsX64 && (c->x64 == 202 || c->x64 == 24 || c->x64 == 10 || c->x64 == 228))
            P.usesThreads = true;
        if (target == native::Target::WindowsX64 && !c->windows) {
            std::string done;  // the calls the compiler does through kernel32, from the one table (Target.cpp)
            for (const OsCall& k : OsCalls())
                if (k.windows) done += std::string(done.empty() ? "" : ", ") + k.name;
            FailAt("OS2031", number,
                   "system call " + std::string(c->name) + " is not done yet on target " + tn +
                       " (Windows has no system calls; the compiler does " + done + " through kernel32)");
        }
    }

    // ---- constants
    bool IsArchConstant(const Expr& e) const {
        return e.kind == ExprKind::Field && e.kids[0]->kind == ExprKind::Name && IsImportAlias(e.kids[0]->text) &&
               mod->imports.at(e.kids[0]->text) == kArchModule && SyscallNumbers().count(e.text);
    }
    // Whole-number literal arithmetic: typed as a whole by the context (design note 2.4).
    // A `const` written without a type is a whole number like a literal (its use gives it a type).
    const ConstInfo* UntypedConst(const Expr& e) {
        if (e.kind == ExprKind::Field) {
            const ConstInfo* q = QualConst(e, false);
            return q && q->untyped ? q : nullptr;
        }
        if (e.kind != ExprKind::Name || !e.qual.empty()) return nullptr;
        int raw = Lookup(e.text);
        if (raw <= -2) {
            const ConstInfo& c = localConsts[static_cast<std::size_t>(-2 - raw)];
            return c.untyped ? &c : nullptr;
        }
        if (raw != -1) return nullptr;
        auto it = mod->consts.find(e.text);
        if (it == mod->consts.end()) return nullptr;
        EnsureConst(it->second);
        const ConstInfo& c = P.consts[static_cast<std::size_t>(it->second)];
        return c.untyped ? &c : nullptr;
    }
    // `const N = 0.5`: an untyped constant that is a float
    const ConstInfo* UntypedFloatConst(const Expr& e) {
        const ConstInfo* c = UntypedConst(e);
        return c && c->isFloat ? c : nullptr;
    }
    bool IsLiteralConst(const Expr& e) {
        switch (e.kind) {
        case ExprKind::Int: return true;
        case ExprKind::Name:
        case ExprKind::Field: {
            const ConstInfo* c = UntypedConst(e);
            if (e.kind == ExprKind::Field && !c) return IsArchConstant(e);
            return c && !c->isFloat;
        }
        case ExprKind::Unary: return e.op == "-" && IsLiteralConst(*e.kids[0]);
        case ExprKind::Binary:
            return e.op != "&&" && e.op != "||" && e.op != "==" && e.op != "!=" && e.op != "<" && e.op != "<=" &&
                   e.op != ">" && e.op != ">=" && !WrapOpName(e.op) && IsLiteralConst(*e.kids[0]) &&
                   IsLiteralConst(*e.kids[1]);
        default: return false;
        }
    }
    // A float literal, an untyped float constant, or arithmetic on those and whole-number literals (`-1.0 / 0.0`): its
    // type comes from where it is used, double when nothing says (design note 17).
    bool IsFloatLiteralConst(const Expr& e) {
        switch (e.kind) {
        case ExprKind::Float: return true;
        case ExprKind::Name:
        case ExprKind::Field: return UntypedFloatConst(e) != nullptr;
        case ExprKind::Unary: return e.op == "-" && IsFloatLiteralConst(*e.kids[0]);
        case ExprKind::Binary: {
            if (e.op != "+" && e.op != "-" && e.op != "*" && e.op != "/") return false;
            const Expr& l = *e.kids[0];
            const Expr& r = *e.kids[1];
            bool lf = IsFloatLiteralConst(l), rf = IsFloatLiteralConst(r);
            return (lf || rf) && (lf || IsLiteralConst(l)) && (rf || IsLiteralConst(r));
        }
        default: return false;
        }
    }
    bool IsAnyLiteral(const Expr& e) { return IsLiteralConst(e) || IsFloatLiteralConst(e); }
    bool IsConstType(const Type* t) const { return t->IsInt() || t == boolT || t->IsFloat() || t->IsChar(); }
    // A use of a text constant (design note 150) becomes the literal itself: lowered, folded and run while compiling
    // exactly as `"text"` written there would be.
    const Type* TextConstUse(Expr& e, const ConstInfo& c) {
        e.kind = ExprKind::Str;
        e.text = c.text;
        e.qual.clear();
        e.kids.clear();
        return strT;
    }

    // ---- float constants. A float is held as its IEEE 754 bits; arithmetic on constants is done at the type's own
    // precision (float results are rounded to float after each step), and an overflow gives inf like the hardware does.
    static std::uint64_t BitsOf(double v, const Type* t) {
        if (t->size == 4) {
            float f = ToF32(v);
            std::uint32_t b = 0;
            std::memcpy(&b, &f, 4);
            return b;
        }
        std::uint64_t b = 0;
        std::memcpy(&b, &v, 8);
        return b;
    }
    // Round a double to float the way the CPU does (values past the largest float and its half step become inf).
    static float ToF32(double d) {
        if (std::isnan(d)) return std::nanf("");
        double a = std::fabs(d);
        if (a >= 3.4028235677973366e38) return d < 0 ? -HUGE_VALF : HUGE_VALF;
        return static_cast<float>(d);
    }
    static double RoundTo(double v, const Type* t) { return t->size == 4 ? static_cast<double>(ToF32(v)) : v; }
    static double FloatOp(const std::string& op, double a, double b, const Type* t) {
        if (t->size == 4) {
            float x = ToF32(a), y = ToF32(b);
            float r = op == "+" ? x + y : op == "-" ? x - y : op == "*" ? x * y : x / y;
            return static_cast<double>(r);
        }
        return op == "+" ? a + b : op == "-" ? a - b : op == "*" ? a * b : a / b;
    }
    // `float as integer`: toward zero, clamped to the integer's range, nan gives 0 (design note 17).
    static i128 FloatToInt(double d, const Type* t) {
        if (std::isnan(d)) return 0;
        int bits = t->size * 8;
        i128 lo = t->isSigned ? -(static_cast<i128>(1) << (bits - 1)) : 0;
        i128 hi = t->isSigned ? (static_cast<i128>(1) << (bits - 1)) - 1 : (static_cast<i128>(1) << bits) - 1;
        if (d <= static_cast<double>(lo)) return lo;
        if (d >= static_cast<double>(hi)) return hi;
        return static_cast<i128>(d);
    }
    static double IntToFloat(i128 v, const Type* t) {
        if (t->size == 4) return static_cast<double>(static_cast<float>(v));
        return static_cast<double>(v);
    }
    static bool ValidChar(i128 v) { return v >= 0 && v <= 0x10FFFF && !(v >= 0xD800 && v <= 0xDFFF); }

    void SetFloat(Expr& e, const Type* t, double v) {
        e.ty = t;
        e.isConst = true;
        e.fvalue = v;
        e.value = static_cast<i128>(BitsOf(v, t));
    }
    double ParseFloat(const Expr& e, const Type* t) {
        double v;
        if (t->size == 4) {
            float f = std::strtof(e.text.c_str(), nullptr);
            if (std::isinf(f)) FailAt("OS2003", e, e.text + " does not fit in float");
            v = f;
        } else {
            v = std::strtod(e.text.c_str(), nullptr);
            if (std::isinf(v)) FailAt("OS2003", e, e.text + " does not fit in double");
        }
        return v;
    }
    // The value of a float-literal expression as type `t`; marks every node of it as a constant of that type.
    double EvalFloat(Expr& e, const Type* t) {
        double v = 0;
        if (IsLiteralConst(e)) {
            i128 iv = Eval(e, i64);
            v = IntToFloat(iv, t);
            if (static_cast<i128>(v) != iv)
                FailAt("OS2003", e, Dec(iv) + " cannot be held exactly by " + t->name);
            SetFloat(e, t, v);
            return v;
        }
        switch (e.kind) {
        case ExprKind::Float: v = ParseFloat(e, t); break;
        case ExprKind::Name: v = RoundTo(UntypedConst(e)->fvalue, t); break;
        case ExprKind::Field: v = RoundTo(QualConst(e, true)->fvalue, t); break;
        case ExprKind::Unary: v = -EvalFloat(*e.kids[0], t); break;
        case ExprKind::Binary: {
            double a = EvalFloat(*e.kids[0], t);
            double b = EvalFloat(*e.kids[1], t);
            v = FloatOp(e.op, a, b, t);
            break;
        }
        default: break;
        }
        SetFloat(e, t, v);
        return v;
    }
    const Type* FloatConstAt(Expr& e, const Type* t) {
        EvalFloat(e, t);
        return t;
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
                if (v > (static_cast<i128>(1) << 64)) FailAt("OS2003", e, e.text + " does not fit in unsigned long");
            }
            break;
        }
        case ExprKind::Field: v = IsArchConstant(e) ? SyscallNumbers().at(e.text) : QualConst(e, true)->value; break;
        case ExprKind::Name: v = UntypedConst(e)->value; break;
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
        if (e.prechecked) {  // looked at already (an operator's left side): its annotations stand
            e.prechecked = false;
            return e.ty;
        }
        if (const Type* inner = OptElem(want))  // `long? x = 5`: the number is a long (then put in Has)
            if (IsAnyLiteral(e)) want = inner;
        if (want && want->kind == Type::Kind::Param && (IsLiteralConst(e) || IsFloatLiteralConst(e)))
            return ParamLiteral(e, want);
        if (IsLiteralConst(e)) {
            if (want && want->IsFloat()) return FloatConstAt(e, want);
            if (IsDynamic(want)) {  // a literal that becomes a dynamic: a long (or, past the longs, an unsigned long)
                i128 v = Eval(e, i64);
                return ConstAt(e, Fits(v, i64) ? i64 : u64);
            }
            return ConstAt(e, want && want->IsInt() ? want : i32);
        }
        if (IsFloatLiteralConst(e)) return FloatConstAt(e, want && want->IsFloat() ? want : f64T);
        const Type* t = CheckInner(e, want);
        e.ty = t;
        if (e.kind == ExprKind::Call) CallError(e, t);
        if (e.kind == ExprKind::Await) AwaitError(e, t);
        if (e.kind == ExprKind::Call && e.callee >= 0) {
            FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
            if (g.lazy && !g.used) g.usedAt = Where(e);  // its mistakes say where it was first called
            g.used = true;
        }
        if (e.kind == ExprKind::Call && e.builtin == 0 && e.callee >= 0 && P.funcs[static_cast<std::size_t>(e.callee)].refResult)
            e.refPlace = true;
        Fold(e);
        return t;
    }

    // `v` as the type `t` holds it: cut to the width, then sign-extended for a signed type.
    static i128 Wrap(i128 v, const Type* t) {
        int bits = t->size * 8;
        unsigned __int128 mask = (static_cast<unsigned __int128>(1) << bits) - 1;
        unsigned __int128 u = static_cast<unsigned __int128>(v) & mask;
        if (t->isSigned && ((u >> (bits - 1)) & 1)) return static_cast<i128>(u) - (static_cast<i128>(1) << bits);
        return static_cast<i128>(u);
    }

    // An expression whose parts are all constants is itself one (so `N * 2` can size an array or label a `case`).
    // A result that does not fit its type is a mistake now, not a wrap at run time.
    void Fold(Expr& e) {
        if (e.isConst) return;
        if (FoldFloat(e)) return;
        if (e.kind == ExprKind::Unary && e.op == "~" && e.kids[0]->isConst && e.ty->IsInt()) {
            e.isConst = true;
            e.value = Wrap(~e.kids[0]->value, e.ty);  // ~ on 128 bits, then cut to the type: the same bits
            return;
        }
        if (e.kind == ExprKind::Unary && (e.op == "-" || e.op == "!") && e.kids[0]->isConst) {
            i128 v = e.op == "-" ? -e.kids[0]->value : (e.kids[0]->value ? 0 : 1);
            if (e.op == "-" && !Fits(v, e.ty)) FailAt("OS2003", e, Dec(v) + " does not fit in " + e.ty->name);
            e.isConst = true;
            e.value = v;
        } else if (e.kind == ExprKind::Cast && e.kids[0]->isConst && e.ty->IsInt() && !e.kids[0]->ty->IsFloat()) {
            e.isConst = true;
            e.value = Wrap(e.kids[0]->value, e.ty);
        } else if (e.kind == ExprKind::Binary && e.kids[0]->isConst && e.kids[1]->isConst &&
                   (e.ty->IsInt() || e.ty == boolT) && !e.kids[0]->ty->IsFloat() && !e.kids[0]->ty->IsChar()) {
            i128 a = e.kids[0]->value, b = e.kids[1]->value, v = 0;
            const std::string& op = e.op;
            bool over = false;
            if (op == "&&") v = a && b;
            else if (op == "||") v = a || b;
            else if (op == "==") v = a == b;
            else if (op == "!=") v = a != b;
            else if (op == "<") v = a < b;
            else if (op == "<=") v = a <= b;
            else if (op == ">") v = a > b;
            else if (op == ">=") v = a >= b;
            else if (op == "+") over = __builtin_add_overflow(a, b, &v);
            else if (op == "-") over = __builtin_sub_overflow(a, b, &v);
            else if (op == "*") over = __builtin_mul_overflow(a, b, &v);
            else if (op == "/" || op == "%") {
                if (b == 0) return;
                v = op == "/" ? a / b : a % b;
            } else if (op == "&") v = a & b;
            else if (op == "|") v = a | b;
            else if (op == "^") v = a ^ b;
            else if (op == "<<") v = a * (static_cast<i128>(1) << static_cast<int>(b));
            else if (op == ">>") v = a >> static_cast<int>(b);
            else if (op == "+%") v = Wrap(a + b, e.ty);  // round E1 (X23): two's complement, never an error
            else if (op == "-%") v = Wrap(a - b, e.ty);
            else if (op == "*%") v = Wrap(static_cast<i128>(static_cast<unsigned __int128>(a) * static_cast<unsigned __int128>(b)), e.ty);
            else return;
            if (e.ty->IsInt() && (over || !Fits(v, e.ty)))
                FailAt("OS2003", e, "the constant does not fit in " + e.ty->name);
            e.isConst = true;
            e.value = v;
        }
    }

    // Constants made of constants: floats, a cast to or from a float, chars, and comparisons of those.
    bool FoldFloat(Expr& e) {
        if (e.kind == ExprKind::Unary && e.op == "-" && e.ty && e.ty->IsFloat() && e.kids[0]->isConst) {
            SetFloat(e, e.ty, -e.kids[0]->fvalue);
            return true;
        }
        if (e.kind == ExprKind::Cast && e.kids[0]->isConst) {
            const Type* from = e.kids[0]->ty;
            const Type* to = e.ty;
            if (to->IsFloat()) {
                double v = from->IsFloat() ? RoundTo(e.kids[0]->fvalue, to) : IntToFloat(e.kids[0]->value, to);
                SetFloat(e, to, v);
                return true;
            }
            if (to->IsInt() && from->IsFloat()) {
                e.isConst = true;
                e.value = FloatToInt(e.kids[0]->fvalue, to);
                return true;
            }
            if (to->IsChar()) {
                if (!ValidChar(e.kids[0]->value)) FailAt("OS2003", e, Dec(e.kids[0]->value) + " is not a valid character");
                e.isConst = true;
                e.value = e.kids[0]->value;
                return true;
            }
            if (to->IsInt() && from->IsChar()) {
                e.isConst = true;
                e.value = Wrap(e.kids[0]->value, to);
                return true;
            }
            return false;
        }
        if (e.kind == ExprKind::Binary && e.kids[0]->isConst && e.kids[1]->isConst) {
            const Type* kt = e.kids[0]->ty;
            if (kt->IsChar()) {  // only comparisons of two chars
                i128 a = e.kids[0]->value, b = e.kids[1]->value;
                const std::string& op = e.op;
                bool r = op == "==" ? a == b : op == "!=" ? a != b : op == "<" ? a < b : op == "<=" ? a <= b : op == ">" ? a > b : a >= b;
                e.isConst = true;
                e.value = r;
                return true;
            }
            if (!kt->IsFloat()) return false;
            double a = e.kids[0]->fvalue, b = e.kids[1]->fvalue;
            const std::string& op = e.op;
            if (e.ty->IsFloat()) {
                SetFloat(e, e.ty, FloatOp(op, a, b, e.ty));
                return true;
            }
            bool r = op == "==" ? a == b : op == "!=" ? a != b : op == "<" ? a < b : op == "<=" ? a <= b : op == ">" ? a > b : a >= b;
            e.isConst = true;
            e.value = r;
            return true;
        }
        return false;
    }

    const Type* Unify(Expr& e, const Type* a, const Type* b) {
        if (a->IsFloat() || b->IsFloat()) {
            if (!(a->IsFloat() && b->IsFloat())) {
                const Type* other = a->IsFloat() ? b : a;
                if (!other->IsInt()) Fail("OS2012", e.line, e.col, "`" + e.op + "` needs numbers, found " + other->name);
                Fail("OS2012", e.line, e.col,
                     "`" + e.op + "` mixes " + a->name + " and " + b->name + ": convert one side with `as`");
            }
            if (a == b) return a;
            Expr& narrow = a == f32T ? *e.kids[0] : *e.kids[1];
            Require(narrow, f32T, f64T);
            return f64T;
        }
        if (!a->IsInt() || !b->IsInt())
            Fail("OS2012", e.line, e.col, "`" + e.op + "` needs integers, found " + (a->IsInt() ? b : a)->name);
        if (a == b) return a;
        if (a->isSigned != b->isSigned)
            Fail("OS2012", e.line, e.col,
                 "`" + e.op + "` mixes " + a->name + " and " + b->name + ": convert one side with `as`");
        return a->size >= b->size ? a : b;
    }

    // ---- typed errors (design note 35)
    // A call of a function that throws must say what happens to its error: `try F(..)` passes it on, `F(..) catch v`
    // gives v instead. An error is never ignored (OS2090), and a call that cannot fail takes neither (OS2094).
    // The function a call runs: a function or method of the program, or the interface method called through a vtable
    // (or, in a generic body checked against its constraints, the constraint's method); null for anything else.
    const FuncInfo* CalledFunc(const Expr& e) const {
        if (e.builtin == kNoBuiltin && e.callee >= 0) return &P.funcs[static_cast<std::size_t>(e.callee)];
        if (e.builtin != kIfaceCall || !e.made) return nullptr;
        if (e.made->kind == Type::Kind::Iface)
            return &P.ifaces[static_cast<std::size_t>(e.made->ifaceId)].methods[static_cast<std::size_t>(e.variant)];
        for (int id : e.made->bounds)
            for (const FuncInfo& m : P.ifaces[static_cast<std::size_t>(id)].methods)
                if (m.name == e.kids[0]->text) return &m;
        return nullptr;
    }
    void CallError(Expr& e, const Type* t) {
        if (e.builtin == kAsyncCall) {  // design note 73: the error comes at the `await` (or Wait) of the task
            if (e.tryKind)
                FailAt("OS2208", e, "a call of an async function gives its task at once and cannot fail here: the error "
                                    "comes at `try await t` (or `try t.Wait()`)");
            return;
        }
        const FuncInfo* called = CalledFunc(e);
        const Type* err = called ? called->error : nullptr;
        std::string display = called ? called->display : std::string(), name = called ? called->name : std::string();
        if (called && called->module == "okay.thread" && name.size() > 8 && name.compare(name.size() - 8, 8, "Throwing") == 0)
            name.erase(name.size() - 8);  // design note 71: the ..Throwing twin goes by the name the program wrote
        if (!called && e.builtin == kCallValue && e.kids[0]->ty) {  // through a function value (design note 50)
            err = e.kids[0]->ty->ferror;
            name = e.kids[0]->kind == ExprKind::Name || e.kids[0]->kind == ExprKind::Field ? e.kids[0]->text : std::string("f");
            display = name;
        }
        if (!err) {
            if (e.tryKind)
                FailAt("OS2094", e, "this call cannot fail (its function does not throw): remove `" +
                                        std::string(e.tryKind == 1 ? "try" : "catch") + "`");
            return;
        }
        if (e.tryKind == 0)
            FailAt("OS2090", e, "`" + display + "` can fail with " + err->name + ", and the error cannot be ignored: "
                                "write `try " + name + "(..)` to pass it on, or `" + name +
                                "(..) catch value` to use a value instead");
        if (e.tryKind == 1) {
            PassError(err, e.line, e.col, "`" + display + "`", &e);
            return;
        }
        if (e.orElse->kind == ExprKind::Leave) {
            // `F(x) catch return v`, `catch continue`, `catch break` (round E1, X14): the error is dropped and the code
            // leaves; the call's value is used only when it did not fail
            e.orElse->ty = t;
            Flow before = flow;
            LeaveCheck(*e.orElse);
            flow = before;
            return;
        }
        if (t == voidT)
            FailAt("OS2090", *e.orElse, "`" + display + "` gives no value, so `catch` has none to give instead: put the "
                                        "call in `try { } catch (" + err->name + " e) { }`");
        // A `ref` result is a place (design note 53): `catch` has a value, not a place, to give instead.
        if (e.builtin == 0 && e.callee >= 0 && P.funcs[static_cast<std::size_t>(e.callee)].refResult)
            FailAt("OS2090", *e.orElse, "`" + display + "` gives a `ref` place, and `catch` can give only a value instead: "
                                        "write `try " + name + "(..)` or put the call in `try { } catch (" + err->name +
                                        " e) { }`");
        Expr& d = *e.orElse;
        Require(d, Check(d, t), t);
        Consume(d, true);
    }
    // An error of type `err` from `what` (at line:col) goes to the innermost `try` block, or up to the caller.
    // The generated `main` of a program file (design note 65) has no `throws`: it takes the type of the first error that
    // leaves the top-level code, and ends through MainError like a `main` that throws (design note 51).
    bool TakesTopLevelError() const { return fn && fn->decl && fn->decl->generated && tries.empty() && !fn->error; }
    void PassError(const Type* err, int line, int col, const std::string& what, Expr* call = nullptr) {
        if (deferDepth_ > 0 && tries.empty()) LeaveDefer(line, col, what + " would pass its error out of the `defer`");
        if (TakesTopLevelError()) fn->error = err;
        if (fn && fn->inferError && !fn->error && tries.empty()) fn->error = err;  // design note 71: a task's error
        const Type* want = !tries.empty() ? TryWant(err) : fn ? fn->error : nullptr;
        if (want && want != err && call) {
            // round E1 (X14): a case of the error type written `Case(from E e)` takes the error E of a `try` call (of
            // any clause's type, design note 211)
            std::vector<const Type*> targets = !tries.empty() ? tries.back().errors : std::vector<const Type*>{want};
            for (const Type* to : targets) {
                int fc = FromCase(to, err);
                if (fc < 0) continue;
                call->errFrom = fc;
                call->errTo = to;
                if (!tries.empty()) {
                    tries.back().fails.push_back(flow);
                    tries.back().failTypes.push_back(to);
                }
                return;
            }
        }
        if (!want) {
            std::string fix = !fn ? std::string("handle it with `catch`")
                            : fn->isLambda ? std::string("this lambda does not throw (it throws only where a function type "
                                                         "`(..) => R throws ") + err->name + "` is wanted): handle it here with `catch` or a `try` block"
                                           : "write `throws " + err->name + "` after the parameters of `" + fn->display +
                                                 "`, or handle it with `catch`";
            Fail("OS2091", line, col, what + " gives an error " + err->name + ", but nothing here takes it: " + fix);
        }
        if (want != err)
            Fail("OS2092", line, col,
                 what + " gives an error " + err->name + ", but " +
                     (!tries.empty() ? "this `try` block catches " + TryCatches()
                      : fn->decl && fn->decl->generated ? "the top-level code throws " + want->name
                                                        : "`" + fn->display + "` throws " + want->name) +
                     ": an error changes type only where the code says how (`try { .. } catch (" + err->name +
                     " e) { throw .. }`, or a case of " + want->name + " written `Case(from " + err->name + " e)`)");
        if (!tries.empty()) {
            tries.back().fails.push_back(flow);
            tries.back().failTypes.push_back(err);
        }
    }

    const Type* CheckInner(Expr& e, const Type* want) {
        switch (e.kind) {
        case ExprKind::Int: return ConstAt(e, i32);  // not reached: literals are constants
        case ExprKind::Float: return FloatConstAt(e, want && want->IsFloat() ? want : f64T);
        case ExprKind::Char:
            e.isConst = true;
            if (want == u8) {  // round E1 (X24): an ASCII character where an unsigned char is wanted is that byte
                if (e.value >= 128)
                    FailAt("OS2002", e, "'" + e.text + "' is not an ASCII character (below 128), so it is not one unsigned "
                                        "char: write its byte value as a number");
                return u8;
            }
            return charT;
        case ExprKind::Bool:
            e.isConst = true;
            e.value = e.boolValue ? 1 : 0;
            return boolT;
        case ExprKind::Str: return strT;
        case ExprKind::Name: {
            if (!e.qual.empty()) return QualifiedName(e);
            int v = Lookup(e.text);
            if (v == -1) v = CaptureNamed(e);
            if (v == -1 && ToThisField(e)) return CheckInner(e, want);
            if (v >= 0 && fn == ctorFn_ && !thisFieldBase_ && fn->vars[static_cast<std::size_t>(v)].isParam &&
                e.text == "this") {
                const std::string unset = CtorFieldsUnset();
                if (!unset.empty())
                    FailAt("OS2250", e, "`this` is used before the constructor sets " + unset + ": a method could read or "
                                        "clean up its zero bytes, so set it first");
            }
            if (v <= -2) {  // a local `const` that has a type
                const ConstInfo& c = localConsts[static_cast<std::size_t>(-2 - v)];
                if (c.isText) return TextConstUse(e, c);
                e.isConst = true;
                e.value = c.value;
                e.fvalue = c.fvalue;
                return c.type;
            }
            if (v == -1)
                if (const Type* cv = ConstParamValue(e.text)) {  // `N` of `<const unsigned long N>` (design note 122)
                    e.isConst = true;
                    e.value = cv->cvalue;
                    return cv->elem;
                }
            auto ci = mod->consts.find(e.text);
            if (v == -1 && ci != mod->consts.end()) {
                EnsureConst(ci->second);
                const ConstInfo& c = P.consts[static_cast<std::size_t>(ci->second)];
                if (c.isText) return TextConstUse(e, c);
                e.isConst = true;
                e.value = c.value;
                e.fvalue = c.fvalue;
                return c.type;
            }
            auto gi = mod->globals.find(e.text);
            if (v == -1 && gi != mod->globals.end()) {
                EnsureGlobal(gi->second);
                e.global = gi->second;
                return P.globals[static_cast<std::size_t>(gi->second)].type;
            }
            if (v < 0) {
                int fi = FindNamed(e.text, *mod, kFindFunc, e.line, e.col);
                if (fi >= 0) return FuncName(e, fi, want);
                if (e.text == "None") return NoneValue(e, want);  // round E1 (X13)
                if (e.text == "os" || e.text == "arch") {  // design note 157 (C-18): the build values as text
                    e.kind = ExprKind::Str;
                    e.text = e.text == "os" ? TargetOs(target) : TargetArch(target);
                    e.qual.clear();
                    return strT;
                }
                if (mod->imports.count(e.text))
                    Fail("OS2001", e.line, e.col, "`" + e.text + "` is a module, not a value");
                DefaultUnseenField(e.text, e.line, e.col);
                if (e.text == "std") Fail("OS2102", e.line, e.col, OldLibraryMessage("std"));  // `std.math.Sqrt(x)`
                TopLevelVariable(e.text, e.line, e.col);
                if (poisoned_.count(e.text)) Poisoned();  // its declaration failed: said there (design note 117)
                FailMeant("OS2001", e.line, e.col, "unknown name `" + e.text + "`", e.text, NamesHere());
            }
            if (!IsSet(v)) Fail("OS2007", e.line, e.col, "`" + e.text + "` is used before it is set");
            if (!fn->vars[static_cast<std::size_t>(v)].viewRoots.empty())
                for (auto& reads : viewLoops_) reads.insert(v);  // read in a loop (the view rule's loop check)
            if (fn->vars[static_cast<std::size_t>(v)].lentFrom >= 0)
                for (auto& reads : pointerLoopReads_) reads.insert(v);  // read in a loop (LoopMoves)
            if (MovedAt(v).first) {
                const VarInfo& vi = fn->vars[static_cast<std::size_t>(v)];
                if (!vi.viewRoots.empty())  // round E5: a view whose string changed since
                    Fail("OS2155", e.line, e.col, "`" + e.text + "` looks into " + RootNames(vi.viewRoots) + ", which was changed, "
                                                      "moved or lent to be changed on line " + std::to_string(MovedAt(v).first) +
                                                      ": a view cannot be used after " + (HoldsSlice(vi.type) ? "its List changes (its items may "
                                                      "have moved); " : "its string changes (its bytes may have moved); ") +
                                                      (vi.type == strT ? "take the view again, or keep a copy "
                                                      "with string(" + e.text + ")" : "set it again after the change"));
                if (vi.lentFrom >= 0)  // round E1: a pattern's name into a variable changed since
                    Fail("OS2059", e.line, e.col, "`" + e.text + "` points into `" + fn->vars[static_cast<std::size_t>(vi.lentFrom)].name +
                                                      "`, which was changed, moved or lent on line " + std::to_string(MovedAt(v).first) +
                                                      ": it cannot be used after that (what it pointed at may be gone)");
                Fail("OS2059", e.line, e.col, "`" + e.text + "` was moved on line " + std::to_string(MovedAt(v).first) +
                                                  ": it cannot be used until it is set again");
            }
            e.var = v;
            if (!deferSets_.empty()) DeferUsesVar(v);
            return fn->vars[static_cast<std::size_t>(v)].type;
        }
        case ExprKind::Unary: return Unary(e, want);
        case ExprKind::Binary: return Binary(e, want);
        case ExprKind::Lambda: return LambdaExpr(e, want);
        case ExprKind::IsType: return IsType(e);
        case ExprKind::Call: {
            callWant_ = want;  // design note 151: a generic call may work out a type parameter from its result's place
            return e.spawn ? Spawn(e) : AsyncCall(e, Call(e));
        }
        case ExprKind::Await: return Await(e);
        case ExprKind::Field: {
            if (e.caseField >= 0) return CaseFieldRead(e);  // round E3: f.Get(v) over a case's values
            if (e.caseMake >= 0) return CaseMake(e);
            Expr& base = *e.kids[0];
            if (EnumInfo* en = EnumOfName(base)) {
                if (const Type* t = EnumMember(e, *en, want, false)) return t;  // E.Count (round E3)
                return EnumCase(e, *en, want, 0);
            }
            if (IsModuleAlias(base)) {
                ResolveQualified(e);
                return CheckInner(e, want);
            }
            if (base.kind == ExprKind::Name && IsImportAlias(base.text))
                Fail("OS2001", e.line, e.col,
                     "`" + base.text + "." + e.text + "` is not in " + mod->imports.at(base.text));
            const bool thisBase = fn == ctorFn_ && base.kind == ExprKind::Name && base.text == "this" && base.qual.empty();
            if (thisBase) {
                auto cf = ctorFields_.find(e.text);
                if (cf != ctorFields_.end() && &e != topTarget_ && !IsSet(cf->second))
                    FailAt("OS2250", e, "`" + e.text + "` is used before the constructor sets it: it cannot start as zeros (" +
                                        ctorWhy_.at(e.text) + "), so it holds no value yet");
                thisFieldBase_ = true;
            }
            const Type* bt = Check(base, nullptr);
            thisFieldBase_ = false;
            Consume(base, false);
            if (e.qual != "$tuple" && IsTuple(bt) && mod->name != "okay.core")  // round E6 (owner default 12): no `.0`, no item names
                Fail("OS2162", e.line, e.col, "a tuple's items have no names: take it apart with `var (a, b) = ..`, or use a "
                                              "struct, whose fields have names");
            if ((bt->kind == Type::Kind::Array || bt->kind == Type::Kind::Slice) && e.text == "length") {
                e.isLength = true;
                if (bt->kind == Type::Kind::Array) {
                    e.isConst = true;
                    e.value = bt->count;
                }
                return u64;
            }
            if (bt == strT && e.text == "length") {  // the number of bytes
                e.isLength = true;
                return u64;
            }
            if (bt->kind == Type::Kind::Struct) {
                if (!e.metaField) DefaultMember(base, e.text, e.line, e.col);  // f.Get(this) of okay.meta may read it
                const StructInfo& si = P.structs[static_cast<std::size_t>(bt->structId)];
                for (std::size_t k = 0; k < si.fields.size(); ++k) {
                    const FieldInfo& f = si.fields[k];
                    if (f.name == e.text) {
                        if (!e.metaField && e.qual != "$tuple") NeedField(bt->structId, k, e.line, e.col);  // design note 75
                        e.fieldOffset = f.offset;
                        if (f.type->kind == Type::Kind::Weak) {  // read as `T?` (design note 38)
                            e.weakField = true;
                            return OptionalOf(f.type->elem, e.line, e.col);
                        }
                        return f.type;
                    }
                }
                if (HasAccessor(si, e.text, true) || HasAccessor(si, e.text, false))
                    return PropertyRead(e, bt);  // design note 75
                FailMeant("OS2010", e.line, e.col, si.name + " has no field `" + e.text + "`", e.text, MemberNames(si, true, true));
            }
            if (bt->kind == Type::Kind::Ptr)
                Fail("OS2010", e.line, e.col, "a pointer has no fields: write (*p)." + e.text);
            if (bt->kind == Type::Kind::Str)
                Fail("OS2010", e.line, e.col, "string_view has no field `" + e.text + "`: it has `length`, `Length()` and `Data()`");
            Fail("OS2010", e.line, e.col, bt->name + " has no field `" + e.text + "`");
        }
        case ExprKind::Index: {
            const Type* bt = Check(*e.kids[0], nullptr);
            if (IsDynamic(bt)) return DynamicIndex(e, want);
            if (bt->kind == Type::Kind::Struct) {
                // x[i] on a struct: x.Get(i), a place to read; Changeable turns it into x.At(i) where it is changed
                const StructInfo& si = P.structs[static_cast<std::size_t>(bt->structId)];
                bool hasGet = si.methods.count("Get") != 0, hasAt = si.methods.count("At") != 0;
                if (!hasGet && !hasAt)
                    Fail("OS2012", e.line, e.col, "`[ ]` on " + si.name + " needs a method `Get` (to read) or `At` (to change)");
                const std::string method = hasGet ? "Get" : "At";
                const FuncInfo& g = P.funcs[static_cast<std::size_t>(si.methods.at(method))];
                if (!g.refResult || g.decl->params.size() != 1)
                    Fail("OS2065", e.line, e.col, "`" + g.display + "` cannot be the `[ ]` operator: it is written `function " + method +
                                                      "(" + (method == "At" ? "ref this" : "this") + ", I index) -> ref T`");
                return IndexAsMethod(e, method, want);
            }
            Consume(*e.kids[0], false);
            Expr& ix = *e.kids[1];
            if (bt->kind == Type::Kind::Ptr) {
                NotThroughVoid(bt, e.line, e.col, "indexing (`p[i]`)");
                NeedUnsafe(e.line, e.col, "indexing a pointer");
                const Type* it = Check(ix, nullptr);
                if (!it->IsInt()) FailAt("OS2002", ix, "expected an integer, found " + it->name);
                return bt->elem;
            }
            if (bt != strT && bt->kind != Type::Kind::Array && bt->kind != Type::Kind::Slice)
                Fail("OS2012", e.line, e.col, "`[ ]` needs an array, a slice, a string_view or a pointer, found " + bt->name);
            if (bt == strT) {  // the byte at an index: an unsigned char (the index is checked against the length while running)
                const Type* sit = Check(ix, IsLiteralConst(ix) ? i64 : nullptr);
                if (!sit->IsInt()) FailAt("OS2002", ix, "expected an integer, found " + sit->name);
                if (ix.isConst && ix.value < 0) FailAt("OS2023", ix, "the index " + Dec(ix.value) + " is out of range");
                return u8;
            }
            if (bt->indexEnum) {  // `T[E]` (round E3): indexed by a value of E
                const Type* it = Check(ix, bt->indexEnum);
                if (it != bt->indexEnum)
                    FailAt("OS2135", ix, bt->name + " is indexed by a value of " + bt->indexEnum->name + ", not " + A(it->name) +
                                             " (write " + bt->indexEnum->name + ".Case, or walk it with foreach)");
                return bt->elem;
            }
            const Type* it = Check(ix, IsLiteralConst(ix) ? i64 : nullptr);
            if (!it->IsInt()) FailAt("OS2002", ix, "expected an integer, found " + it->name);
            if (ix.isConst) {
                if (ix.value < 0) FailAt("OS2023", ix, "the index " + Dec(ix.value) + " is out of range");
                if (bt->kind == Type::Kind::Array && ix.value >= bt->count)
                    FailAt("OS2023", ix, "the index " + Dec(ix.value) + " is out of range for " + bt->name);
            }
            return bt->elem;
        }
        case ExprKind::Slice: {
            const Type* bt = Check(*e.kids[0], nullptr);
            if (bt->kind == Type::Kind::Ptr) {  // round E6 (X22): `p[a..b]` in unsafe code, the slice of b - a items at p + a
                NotThroughVoid(bt, e.line, e.col, "a slice (`p[a..b]`)");
                if (unsafeDepth == 0)
                    Fail("OS2009", e.line, e.col, "a slice of a pointer (`p[a..b]`) needs an `unsafe` block: nothing checks "
                                                  "that the items are there");
                if (!e.kids[1] || !e.kids[2])
                    Fail("OS2012", e.line, e.col, "a slice of a pointer names both ends (`p[0..n]`): a pointer has no length");
                for (int k = 1; k <= 2; ++k) {
                    const Type* it = Check(*e.kids[static_cast<std::size_t>(k)], IsLiteralConst(*e.kids[static_cast<std::size_t>(k)]) ? u64 : nullptr);
                    if (!it->IsInt()) FailAt("OS2002", *e.kids[static_cast<std::size_t>(k)], "expected an integer, found " + it->name);
                }
                return SliceOf(bt->elem);
            }
            if (bt != strT && bt->kind != Type::Kind::Array && bt->kind != Type::Kind::Slice)
                Fail("OS2012", e.line, e.col, "`[a..b]` needs an array, a slice or a string_view, found " + bt->name);
            i128 lo = 0, hi = 0;
            bool haveLo = false, haveHi = false;
            for (int k = 1; k <= 2; ++k) {
                if (!e.kids[static_cast<std::size_t>(k)]) continue;
                Expr& x = *e.kids[static_cast<std::size_t>(k)];
                const Type* it = Check(x, IsLiteralConst(x) ? i64 : nullptr);
                if (!it->IsInt()) FailAt("OS2002", x, "expected an integer, found " + it->name);
                if (!x.isConst) continue;
                if (x.value < 0) FailAt("OS2023", x, "the range limit " + Dec(x.value) + " is out of range");
                if (k == 1) { lo = x.value; haveLo = true; } else { hi = x.value; haveHi = true; }
            }
            if (bt->kind == Type::Kind::Array) {
                if (haveHi && hi > bt->count)
                    FailAt("OS2023", *e.kids[2], "the range end " + Dec(hi) + " is past the end of " + bt->name);
                if (haveLo && lo > bt->count)
                    FailAt("OS2023", *e.kids[1], "the range start " + Dec(lo) + " is past the end of " + bt->name);
            }
            if (haveLo && haveHi && lo > hi)
                FailAt("OS2023", *e.kids[1], "the range " + Dec(lo) + ".." + Dec(hi) + " runs backwards");
            // a part of a read-only slice or of a constant array is a read-only slice (design note 210)
            if (bt->readOnly || (bt->kind == Type::Kind::Array && ConstArrayRoot(*e.kids[0]))) return ReadOnlySliceOf(bt->elem);
            return bt == strT ? strT : SliceOf(bt->elem);
        }
        case ExprKind::ArrayLit: {
            if (e.op == ":" || CollectionKind(want) == 1) return CollectionLiteral(e, want);  // design note 126
            const Type* elemWant = want && (want->kind == Type::Kind::Array || want->kind == Type::Kind::Slice) ? want->elem : nullptr;
            if (e.kids.empty()) Fail("OS2002", e.line, e.col, "an array needs at least one value");
            const Type* et = elemWant;
            if (!et) {
                et = Check(*e.kids[0], nullptr);
                if (et == voidT) FailAt("OS2002", *e.kids[0], "expected a value, found void");
            }
            for (auto& k : e.kids) {
                Require(*k, Check(*k, et), et);
                Consume(*k, true);
            }
            if (ContainsSlice(et))
                Fail("OS2011", e.line, e.col, "a slice inside an array is not in the language yet (stage 5: borrows)");
            if (static_cast<long long>(e.kids.size()) * (et->size > 0 ? et->size : 1) > kMaxArrayBytes)
                Fail("OS2021", e.line, e.col, "this array is too large (the limit is 1 MiB)");
            const Type* at = ArrayOf(et, static_cast<long long>(e.kids.size()));
            if (want && want->indexEnum && want->elem == et && want->count == at->count) return want;  // `T[E]` (round E3)
            if (want && want->kind == Type::Kind::Array && want != at)
                Fail("OS2002", e.line, e.col,
                     "expected " + want->name + " (" + std::to_string(want->count) + " values), found " +
                         std::to_string(e.kids.size()) + " values");
            return at;
        }
        case ExprKind::Cast: return Cast(e);
        case ExprKind::StructLit:
            if (e.text == "$event" && IsEvent(want)) e.text = TypeRefOf(want, e.line, e.col)->name;  // an empty event
            return StructLit(e);
        case ExprKind::IfExpr: return IfValue(e, want);
        case ExprKind::MatchExpr: return MatchValue(e, want);
        case ExprKind::Coalesce: return CoalesceValue(e, want);
        case ExprKind::With: return WithValue(e);
        case ExprKind::Interp: return InterpValue(e);
        case ExprKind::Tuple: return TupleValue(e, want);
        case ExprKind::Range:
            FailAt("OS2161", e, "a range is walked, not kept: `for i in a..b`, `foreach (i in a..b)`, or the start of a "
                                "query (`(a..b).Convert(..)`)");
        case ExprKind::Query: return e.ty;  // checked where it was made
        case ExprKind::AttrRef: break;
        case ExprKind::Leave:
            FailAt("OS2105", e, "`" + LeaveWord(e) + "` gives no value: it can stand as a branch of an `if` or an arm of a "
                                "`match` used as a value, after `??`, or after `catch`");
        }
        return voidT;
    }

    const Type* Unary(Expr& e, const Type* want) {
        Expr& k = *e.kids[0];
        if (e.op == "-") {
            const Type* t = Check(k, want);
            if (t->IsFloat()) return t;
            if (t->simd) {  // every lane negated (design note 61)
                if (!VecFloat(t) && !t->elem->isSigned)
                    Fail("OS2012", e.line, e.col, "`-` needs a signed integer or a float vector, found " + t->name);
                Consume(k, false);
                e.builtin = kVecOp;
                e.vecOp = kVNeg;
                e.made = t;
                return t;
            }
            if (t->kind == Type::Kind::Param) {  // round E2: each instance checks its own type (an unsigned one refuses)
                NeedParam(t, kNumber, "`-`", e.line, e.col);
                return t;
            }
            if (t->kind == Type::Kind::Struct) {
                k.prechecked = true;
                return OperatorCall(e, t, want);
            }
            if (!t->IsInt() || !t->isSigned)
                Fail("OS2012", e.line, e.col, "`-` needs a signed integer or a float, found " + t->name);
            return t;
        }
        if (e.op == "!") {
            const Type* t = Check(k, boolT);
            if (t != boolT)
                Fail("OS2012", e.line, e.col, (e.text == "until" ? "`until` needs a bool condition, found " :
                                                                     "`!` needs a bool, found ") + t->name);
            return boolT;
        }
        if (e.op == "~") {  // every bit turned around (design note 82); the result has the operand's type
            const Type* t = Check(k, want);
            if (t->kind == Type::Kind::Param) {
                NeedParam(t, kInteger, "`~`", e.line, e.col);
                return t;
            }
            if (t == boolT) Fail("OS2012", e.line, e.col, "`~` needs a whole number, found bool (`!` turns a bool around)");
            if (t->simd) {  // every bit of every lane turned around, as v.Not() (design note 112)
                if (VecFloat(t))
                    Fail("OS2012", e.line, e.col, "`~` needs a whole number, found " + t->name +
                                                  " (float lanes: `T.FromBits` gives an integer vector of the same bits)");
                Consume(k, false);
                e.builtin = kVecOp;
                e.vecOp = kVNot;
                e.made = t;
                return t;
            }
            if (!t->IsInt()) Fail("OS2012", e.line, e.col, "`~` needs a whole number, found " + t->name);
            return t;
        }
        if (e.op == "*") {
            NeedUnsafe(e.line, e.col, "`*`");
            const Type* t = Check(k, nullptr);
            if (t->kind != Type::Kind::Ptr) Fail("OS2012", e.line, e.col, "`*` needs a pointer, found " + t->name);
            NotThroughVoid(t, e.line, e.col, "reading or writing through it (`*p`)");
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
            } else if (v <= -2 || mod->consts.count(root->text)) {
                FailAt("OS2019", k, "a constant has no address");
            }
        } else if (!((root->kind == ExprKind::Unary && root->op == "*") || root->kind == ExprKind::Index)) {
            FailAt("OS2019", k, "this has no address: only variables, fields, *p and p[i] have one");
        }
        const Type* inner = Check(k, nullptr);
        if (k.kind == ExprKind::Field && k.isLength) FailAt("OS2019", k, "`length` has no address");
        if (const Expr* ca = ConstArrayRoot(k)) ConstArrayChanged(*ca, k, "it has no address (a pointer could change it)");
        return PtrTo(inner);
    }

    // Design note 117 (warning OS3006): a comparison whose answer the type already gives: an unsigned value is never
    // below 0 and always at least 0. Only for a literal 0 written beside a value that is not a constant, in code a
    // person wrote for one type (not a generic's copy).
    void AlwaysCompare(const Expr& e, const Expr& l, const Expr& r, const Type* a, const Type* b) {
        if (!fn || !a->IsInt() || !b->IsInt()) return;
        const auto zero = [](const Expr& x) { return x.kind == ExprKind::Int && x.isConst && x.value == 0; };
        const char* answer = nullptr;
        const Type* t = nullptr;
        if (zero(r) && !l.isConst && !a->isSigned) {
            t = a;
            answer = e.op == "<" ? "false" : e.op == ">=" ? "true" : nullptr;
        } else if (zero(l) && !r.isConst && !b->isSigned) {
            t = b;
            answer = e.op == ">" ? "false" : e.op == "<=" ? "true" : nullptr;
        }
        if (!answer) return;
        Diagnostic d;
        d.code = "OS3006";
        d.file = fn->file;
        d.line = e.line;
        d.col = e.col;
        d.warning = true;
        d.message = std::string("this comparison is always ") + answer + ": " + A(t->name) + " is never below 0";
        report_->warnings.push_back(std::move(d));
    }
    // Step 13 (warning OS3008): the result of a call is dropped, and the call can change nothing, so dropping it is a
    // mistake (`v.Normalized()` written for `v = v.Normalized()`). "Changes nothing" is kept narrow so the warning is
    // never wrong: a method of a struct (not a class) whose fields hold no pointer, class object, slice or function
    // value, that takes `this` and every other parameter to read only (none of them such a value either), and whose
    // body is one `return` of an expression that calls nothing but other such methods (no `unsafe`, no print, no
    // library call). Only in code a person wrote for one type (not a generic's copy); a call with `try` is left alone.
    static bool PlainType(const Program& P, const Type* t, int depth = 0) {
        if (!t || depth > 8) return false;
        switch (t->kind) {
        case Type::Kind::Int: case Type::Kind::Bool: case Type::Kind::Float: case Type::Kind::Char: case Type::Kind::Enum:
            return true;
        case Type::Kind::Array:
            return PlainType(P, t->elem, depth + 1);
        case Type::Kind::Struct: {
            if (t->isClass) return false;
            for (const StructInfo& si : P.structs)
                if (si.type == t) {
                    for (const FieldInfo& f : si.fields)
                        if (!PlainType(P, f.type, depth + 1)) return false;
                    return true;
                }
            return false;
        }
        default:
            return false;  // strings, pointers, slices, functions, interfaces, class objects: they reach other memory
        }
    }
    bool PureMethod(int callee, int depth = 0) const {
        if (callee < 0 || depth > 4) return false;
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(callee)];
        if (g.methodOf < 0 || !g.result || g.result == voidT || g.refResult || g.isUnsafe || !g.decl || !g.decl->body ||
            g.decl->cExtern || P.structs[static_cast<std::size_t>(g.methodOf)].isClass || !PlainType(P, g.result))
            return false;
        for (std::size_t i = 0; i < g.params.size(); ++i)
            if ((i < g.modes.size() && g.modes[i] != ParamMode::Read) || !PlainType(P, g.params[i])) return false;
        const Stmt& b = *g.decl->body;
        if (b.kind != StmtKind::Block || b.body.size() != 1 || !b.body[0] || b.body[0]->kind != StmtKind::Return ||
            !b.body[0]->expr)
            return false;
        return PureExpr(*b.body[0]->expr, depth);
    }
    bool PureExpr(const Expr& e, int depth) const {
        if (e.kind == ExprKind::Call && !PureMethod(e.callee, depth + 1)) return false;
        if (e.lambda || e.stmt || e.tryKind != 0) return false;
        for (std::size_t i = e.kind == ExprKind::Call ? 1 : 0; i < e.kids.size(); ++i)
            if (e.kids[i] && !PureExpr(*e.kids[i], depth)) return false;
        if (e.kind == ExprKind::Call && !e.kids.empty() && e.kids[0] && e.kids[0]->kind == ExprKind::Field &&
            !e.kids[0]->kids.empty() && e.kids[0]->kids[0] && !PureExpr(*e.kids[0]->kids[0], depth))
            return false;
        return !e.orElse || PureExpr(*e.orElse, depth);
    }
    void UnusedResult(const Expr& e) {
        if (!report_ || !fn || !fn->tbind.empty() || e.kind != ExprKind::Call || e.tryKind != 0) return;
        if (!PureMethod(e.callee)) return;
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        Diagnostic d;
        d.code = "OS3008";
        d.file = fn->file;
        d.line = e.line;
        d.col = e.col;
        d.warning = true;
        d.message = "the result of `" + g.decl->name + "` is not used, and the call changes nothing (`" + g.decl->name +
                    "` only works out a value): use the result, or remove the call";
        report_->warnings.push_back(std::move(d));
    }
    const Type* Binary(Expr& e, const Type* want) {
        Expr& l = *e.kids[0];
        Expr& r = *e.kids[1];
        const std::string& op = e.op;
        // round E1 (X24): an ASCII character literal beside an unsigned char is that byte (`c == '/'`, `b - '0'`)
        if (ByteLit(l) != ByteLit(r) && op != "&&" && op != "||") {
            Expr& other = ByteLit(l) ? r : l;
            Expr& lit = ByteLit(l) ? l : r;
            if (!IsAnyLiteral(other) && other.kind != ExprKind::Leave) {
                const Type* ot = Check(other, nullptr);
                other.prechecked = true;
                if (ot == u8) {
                    Check(lit, u8);
                    lit.prechecked = true;
                }
            }
        }
        if (WrapOpName(op)) {  // round E1 (X23): `+%` `-%` `*%` wrap (two's complement), also in a debug build
            const Type* t = nullptr;
            // a literal beside a whole number takes its type; one that cannot (`x +% 1.5`) is the mix of the two (it
            // was compiled as the double's bits read as a whole number; design note 146)
            if (IsAnyLiteral(l) && !IsAnyLiteral(r)) {
                t = Check(r, want);
                if (t->IsInt()) {
                    const Type* lt = Check(l, t);
                    if (lt != t) t = Unify(e, lt, t);
                }
            } else {
                t = Check(l, want);
                if (t->IsInt() && IsAnyLiteral(r)) {
                    const Type* rt = Check(r, t);
                    if (rt != t) t = Unify(e, t, rt);
                } else if (t->IsInt()) {
                    t = Unify(e, t, Check(r, want));
                }
            }
            if (t->kind == Type::Kind::Param) return ParamBinary(e, want);
            if (!t->IsInt())
                Fail("OS2012", e.line, e.col, "`" + op + "` wraps whole numbers, found " + t->name +
                                                  (t->IsFloat() ? " (write `" + op.substr(0, 1) + "` for float and double)" : std::string()));
            return t;
        }
        if (op == "&&" || op == "||") {
            const Type* a = Check(l, boolT);
            if (a != boolT) FailAt("OS2002", l, "expected bool, found " + a->name);
            const Type* b = Check(r, boolT);
            if (b != boolT) FailAt("OS2002", r, "expected bool, found " + b->name);
            return boolT;
        }
        if (const Type* vt = VecBinary(e, want)) return vt;
        bool cmp = op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=";
        if (!IsAnyLiteral(l) && op != "<<" && op != ">>" && op != "&" && op != "|" && op != "^") {
            const Type* lt = Check(l, cmp ? nullptr : want);
            l.prechecked = true;
            if (lt->isClass && (op == "==" || op == "!=") &&
                !P.structs[static_cast<std::size_t>(lt->structId)].methods.count("Equals")) {
                // two references to class objects: the same object or not (design note 38)
                const Type* rt = Check(r, lt);
                if (rt != lt) Fail("OS2012", e.line, e.col, "`" + op + "` compares " + lt->name + " and " + rt->name);
                Consume(l, false);
                Consume(r, false);
                e.builtin = kClassSame;
                return boolT;
            }
            if (IsTextString(lt) && cmp) {
                // design note 101: a string and a string_view compare their bytes, as two string_views do (the string
                // is read as its view, `s.AsStr()`); two strings keep string's Equals and Compare
                const Type* rt = Check(r, nullptr);
                r.prechecked = true;
                if (rt == strT) {
                    Require(l, lt, strT);
                    l.prechecked = true;
                    lt = strT;
                }
            }
            if (lt->kind == Type::Kind::Struct) return OperatorCall(e, lt, want);
            if (lt->kind == Type::Kind::Param) return ParamBinary(e, want);
            if ((op == "==" || op == "!=") && (IsArrayValue(lt) || (lt->kind == Type::Kind::Enum && lt->payload)))
                return ValueEquality(e, lt);  // round E3: value by value
            if (lt == strT && cmp && op != "==" && op != "!=") {
                // round E2: text in byte order (which is code point order for UTF-8): okay.core's StrCompare
                const Type* rt = Check(r, strT);
                if (IsTextString(rt)) {  // design note 101: a string_view and a string, by bytes
                    Require(r, rt, strT);
                    rt = strT;
                }
                if (rt != strT) Fail("OS2012", e.line, e.col, "`" + op + "` compares " + lt->name + " and " + rt->name);
                e.builtin = kStrCompare;
                return boolT;
            }
        }
        if (!IsAnyLiteral(r) && op != "<<" && op != ">>" && op != "&" && op != "|" && op != "^") {
            // a value on the left and a dynamic on the right (`1 + d`, `"a" == d`): the left becomes a dynamic first. The
            // right side is checked with the hint the code below would give it (it is then prechecked for that code).
            const Type* hint = want;
            if (cmp) hint = !IsAnyLiteral(l) && l.ty && (l.ty->IsInt() || l.ty->IsFloat()) ? l.ty : nullptr;
            const Type* rt = Check(r, hint);
            r.prechecked = true;
            if (IsDynamic(rt)) {
                const Type* lt = Check(l, nullptr);
                ToDynamic(l, lt);
                l.prechecked = true;
                return OperatorCall(e, rt, want);
            }
        }
        if (cmp) {
            const Type *a = nullptr, *b = nullptr;
            if (IsAnyLiteral(l) && !IsAnyLiteral(r)) {
                b = Check(r, nullptr);
                if (b->kind == Type::Kind::Param) {
                    r.prechecked = true;
                    return ParamBinary(e, want);
                }
                a = Check(l, b->IsInt() || b->IsFloat() ? b : nullptr);
            } else {
                a = Check(l, nullptr);
                b = Check(r, a->IsInt() || a->IsFloat() ? a : nullptr);
            }
            if (a == strT && IsTextString(b)) {  // design note 101: `view == s`, `"x" == s` compare the bytes
                Require(r, b, strT);
                b = strT;
            }
            if (a->IsChar() || b->IsChar()) {
                if (a != b) Fail("OS2012", e.line, e.col, "`" + op + "` compares " + a->name + " and " + b->name);
            } else if (a->IsFloat() || b->IsFloat()) {
                if (!(a->IsFloat() && b->IsFloat()))
                    Fail("OS2012", e.line, e.col, "`" + op + "` compares " + a->name + " and " + b->name);
                Unify(e, a, b);
            } else if (a->IsInt() || b->IsInt()) {
                Unify(e, a, b);
                if (report_ && !bind && metaItems_.empty()) AlwaysCompare(e, l, r, a, b);
            } else if (a != b) {
                Fail("OS2012", e.line, e.col, "`" + op + "` compares " + a->name + " and " + b->name);
            } else if (a == strT && (op == "==" || op == "!=")) {
                e.builtin = kStrEq;
            } else if (a->kind == Type::Kind::Enum) {
                if (a->payload)
                    Fail("OS2012", e.line, e.col, "`" + op + "` cannot compare " + a->name + " values (they carry data): use `match`");
                if (op != "==" && op != "!=") Fail("OS2012", e.line, e.col, "`" + op + "` does not order " + a->name + " values");
            } else if (a->kind == Type::Kind::Bool) {
                if (op != "==" && op != "!=") Fail("OS2012", e.line, e.col, "`" + op + "` does not order bool values");
            } else if (a->kind != Type::Kind::Ptr) {
                Fail("OS2012", e.line, e.col, "`" + op + "` cannot compare " + a->name + " values");
            }
            return boolT;
        }
        if (op == "<<" || op == ">>") {
            const Type* a = Check(l, want && (want->IsInt() || want->kind == Type::Kind::Param) ? want : nullptr);
            if (a->kind == Type::Kind::Param) {
                l.prechecked = true;
                return ParamBinary(e, want);
            }
            if (!a->IsInt()) Fail("OS2012", e.line, e.col, "`" + op + "` needs an integer, found " + a->name);
            const Type* b = Check(r, nullptr);
            if (!b->IsInt()) FailAt("OS2002", r, "expected an integer, found " + b->name);
            if (r.isConst && (r.value < 0 || r.value >= a->size * 8)) {
                // round E1: an unsigned char or unsigned short shifted left past its width where a wider unsigned
                // type is wanted (`unsigned int v = p[i] << 16`) is widened to that type first
                if (op == "<<" && r.value >= 0 && !a->isSigned && a->size <= 2 && want && want->IsInt() &&
                    !want->isSigned && r.value < want->size * 8)
                    return want;
                FailAt("OS2015", r, "shift by " + Dec(r.value) + " is past the width of " + a->name);
            }
            return a;
        }
        // + - * / % & | ^
        const Type* t = nullptr;
        if (IsAnyLiteral(l)) {
            const Type* b = Check(r, want);
            if (b->kind == Type::Kind::Param) {
                r.prechecked = true;
                return ParamBinary(e, want);
            }
            if (!b->IsInt() && !b->IsFloat()) Fail("OS2012", e.line, e.col, "`" + op + "` needs integers, found " + b->name);
            t = FloatLiteralSide(e, b, Check(l, b), IsAnyLiteral(r));
        } else {
            const Type* a = Check(l, want);
            if (a->kind == Type::Kind::Param) {
                l.prechecked = true;
                return ParamBinary(e, want);
            }
            if (a->kind == Type::Kind::Ptr && (op == "+" || op == "-")) {
                NotThroughVoid(a, e.line, e.col, "pointer arithmetic");
                NeedUnsafe(e.line, e.col, "pointer arithmetic");
                const Type* b = Check(r, nullptr);
                if (b->kind == Type::Kind::Ptr) {
                    // `q - p` (design note 116.6): how many elements p is before q, a long (negative when q is first).
                    // Both point into one array, which is the unsafe code's promise, as in every pointer use.
                    if (op == "+") Fail("OS2012", e.line, e.col, "two pointers cannot be added (`q - p` is how far apart they are)");
                    if (b != a)
                        Fail("OS2002", e.line, e.col,
                             "`-` between pointers needs two pointers of one type, found " + a->name + " and " + b->name);
                    if (a->elem->kind == Type::Kind::Struct) Layout(a->elem->structId);
                    if (a->elem->kind == Type::Kind::Enum) LayoutEnum(a->elem->enumId);
                    if (a->elem->size == 0)
                        Fail("OS2012", e.line, e.col, a->elem->name + " takes no bytes, so pointers to it are no distance apart");
                    e.builtin = kPtrDiff;
                    return i64;
                }
                if (!b->IsInt()) FailAt("OS2002", r, "expected an integer, found " + b->name);
                return a;
            }
            if (IsAnyLiteral(r)) {
                if (!a->IsInt() && !a->IsFloat()) Fail("OS2012", e.line, e.col, "`" + op + "` needs integers, found " + a->name);
                t = FloatLiteralSide(e, a, Check(r, a), false);
            } else {
                t = Unify(e, a, Check(r, want));
            }
        }
        if (t->IsFloat() && (op == "%" || op == "&" || op == "|" || op == "^"))
            Fail("OS2012", e.line, e.col, "`" + op + "` needs integers, found " + t->name);
        if ((op == "/" || op == "%") && t->IsInt() && r.isConst && r.value == 0) FailAt("OS2015", r, "division by zero");
        return t;
    }

    // Design note 112: a float literal beside a whole number in `+ - * / % & | ^` (`7.5 % 2`, `7.5 + a` with a long a)
    // was given the whole number's type, so the operation ran on the float's bits. `other` is the other side's type,
    // `lit` what the literal side was checked as. Beside an integer variable it is the mix any two variables give
    // (OS2012, "convert one side with `as`"); beside another literal (`7.5 % 2`) the operation is on double, so `%`
    // and the bit operators say they need integers, as `7.5 % 2.0` does.
    const Type* FloatLiteralSide(Expr& e, const Type* other, const Type* lit, bool otherIsLiteral) {
        if (!lit->IsFloat() || !other->IsInt()) return other;
        if (otherIsLiteral) return lit;
        return Unify(e, other, lit);
    }

    // ---- operators on structs (23.4: only value structs; arithmetic, comparison and indexing; each one a method with
    // a fixed name; section 29). `a + b` is a.Plus(b), `-a` a.Negate(), `a == b` a.Equals(b), `a != b` !a.Equals(b),
    // `a < b` a.Compare(b) < 0 (and <=, >, >= the same way: Compare gives a negative number, 0 or a positive one), and
    // `x[i]` x.Get(i), or x.At(i) where the place is changed. The left side is the one the method is called on, and
    // it is worked out first, as for numbers.
    static Expr MakeNode(ExprKind k, int line, int col) {
        Expr n;
        n.kind = k;
        n.line = line;
        n.col = col;
        return n;
    }
    // `recv.method(args...)`: e becomes the call (recv and args are moved in).
    static void ToMethodCall(Expr& e, std::unique_ptr<Expr> recv, const std::string& method, std::vector<std::unique_ptr<Expr>> args) {
        auto f = std::make_unique<Expr>(MakeNode(ExprKind::Field, e.line, e.col));
        f->text = method;
        f->kids.push_back(std::move(recv));
        std::vector<std::unique_ptr<Expr>> kids;
        kids.push_back(std::move(f));
        for (auto& a : args) kids.push_back(std::move(a));
        e.kind = ExprKind::Call;
        e.op.clear();
        e.kids = std::move(kids);
    }
    const Type* OperatorCall(Expr& e, const Type* lt, const Type* want) {
        const StructInfo& si = P.structs[static_cast<std::size_t>(lt->structId)];
        const std::string op = e.op;
        const bool unary = e.kind == ExprKind::Unary;
        static const std::map<std::string, std::string> names = {
            {"+", "Plus"}, {"-", "Minus"}, {"*", "Times"}, {"/", "Divide"}, {"%", "Remainder"},
            {"==", "Equals"}, {"!=", "Equals"}, {"<", "Compare"}, {"<=", "Compare"}, {">", "Compare"}, {">=", "Compare"}};
        const std::string method = unary ? "Negate" : names.at(op);
        auto m = si.methods.find(method);
        if (m == si.methods.end())
            Fail("OS2012", e.line, e.col,
                 "`" + op + "` on " + si.name + " needs a method `" + method + "` (operators on structs are methods with fixed " +
                     "names: Plus, Minus, Times, Divide, Remainder, Negate, Equals, Compare, Get and At)");
        // A class, or a struct that needs cleanup, works as any other: the operator is a method call (ToMethodCall), and
        // a call's operands and result are counted and cleaned up as a call's are (`a + b + c` included).
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(m->second)];
        const std::size_t want1 = unary ? 0 : 1;
        if (g.decl->params.size() != want1 || g.modes[0] != ParamMode::Read || g.refResult)
            Fail("OS2065", e.line, e.col,
                 "`" + g.display + "` cannot be the `" + op + "` operator: it is written `function " + method + "(this" +
                     (unary ? "" : ", T other") + ") -> T`");
        if (method == "Equals" && g.result != boolT)
            Fail("OS2065", e.line, e.col, "`" + g.display + "` cannot be the `" + op + "` operator: it must return bool");
        if (method == "Compare" && !(g.result->IsInt() && g.result->isSigned))
            Fail("OS2065", e.line, e.col,
                 "`" + g.display + "` cannot be the `" + op + "` operator: it must return a signed integer (below 0, 0 or above 0)");
        std::unique_ptr<Expr> recv = std::move(e.kids[0]);
        std::vector<std::unique_ptr<Expr>> args;
        if (!unary) args.push_back(std::move(e.kids[1]));
        if (method == "Equals" && op == "!=") {
            auto call = std::make_unique<Expr>(MakeNode(ExprKind::Call, e.line, e.col));
            ToMethodCall(*call, std::move(recv), method, std::move(args));
            e.kind = ExprKind::Unary;
            e.op = "!";
            e.kids.clear();
            e.kids.push_back(std::move(call));
            return CheckInner(e, want);
        }
        if (method == "Compare") {
            auto call = std::make_unique<Expr>(MakeNode(ExprKind::Call, e.line, e.col));
            ToMethodCall(*call, std::move(recv), method, std::move(args));
            auto zero = std::make_unique<Expr>(MakeNode(ExprKind::Int, e.line, e.col));
            zero->text = "0";
            e.kids.clear();
            e.kids.push_back(std::move(call));
            e.kids.push_back(std::move(zero));
            return CheckInner(e, want);  // still the comparison op, now of two numbers
        }
        ToMethodCall(e, std::move(recv), method, std::move(args));
        return CheckInner(e, want);
    }

    // Inside a method, `Min(a, b)` where the struct's own Min takes another number of arguments and a function Min of the
    // module (or the prelude) is seen: that function (round E3: math.Fieldwise's Min calls okay.math's Min).
    bool FreeFunctionFits(const std::string& name, std::size_t nargs) {
        const StructInfo& si = P.structs[static_cast<std::size_t>(Outermost()->methodOf)];
        const FuncInfo& m = P.funcs[static_cast<std::size_t>(si.methods.at(name))];
        if (!m.decl || m.decl->params.size() == nargs) return false;
        return FindNamed(name, *mod, kFindFunc, 0, 0) >= 0;
    }
    // A call (design note 75: a callee that takes no named arguments is refused after it is looked at).
    const Type* Call(Expr& e) {
        const Type* t = CallInner(e);
        if (!e.argNames.empty()) {
            const Expr& c = *e.kids[0];
            NoNames(e, "`" + (c.kind == ExprKind::Field && !c.kids.empty() && c.kids[0]->kind == ExprKind::Name
                                  ? c.kids[0]->text + "." + c.text : c.text) + "`");
        }
        return t;
    }
    const Type* CallInner(Expr& e) {
        if (e.caseMake >= 0) return CaseMake(e);  // round E3: c.Make(..) of a meta.Cases loop
        Expr& callee = *e.kids[0];
        std::size_t nargs = e.kids.size() - 1;
        if (callee.kind != ExprKind::Name && callee.kind != ExprKind::Field) {  // `MakeAdder(2)(5)`: a value's call
            const Type* ft = Check(callee, nullptr);
            if (ft->kind != Type::Kind::Func && ft->kind != Type::Kind::CFunc)
                FailAt("OS2002", callee, "" + A(ft->name) + " cannot be called");
            return CallValue(e, ft);
        }
        if (callee.kind == ExprKind::Name && !callee.qual.empty()) {  // a call the checker made (design note 62): no lookup
            const ModScope& owner = ScopeOf(callee.qual);
            auto fi = owner.funcs.find(callee.text);
            if (fi != owner.funcs.end()) return CallFunction(e, fi->second, callee, callee.text);
        }
        if (callee.kind == ExprKind::Name && Outermost() && Outermost()->methodOf >= 0 && Lookup(callee.text) == -1 &&
            !(fn && fn->isLambda && Capture(callee.text) >= 0) &&
            P.structs[static_cast<std::size_t>(Outermost()->methodOf)].methods.count(callee.text) &&
            DefaultSees(callee.text) && !FreeFunctionFits(callee.text, nargs)) {
            // inside a method, another method of the same struct is called on its own: `Other()` is `this.Other()`
            auto self = std::make_unique<Expr>();
            self->kind = ExprKind::Name;
            self->text = "this";
            self->line = callee.line;
            self->col = callee.col;
            callee.kind = ExprKind::Field;
            callee.kids.push_back(std::move(self));
        }
        if (callee.kind == ExprKind::Name) {
            const std::string& name = callee.text;
            int cv = Lookup(name);
            if (cv == -1) cv = CaptureNamed(callee);
            if (cv >= 0) return CallVariable(e);
            if (ThisField(name) && ToThisField(callee)) return Call(e);  // a field holding a function value: this.f(..)
            if (mod->globals.count(name) && !mod->funcs.count(name)) return CallVariable(e);  // a module variable
            if (name == "print" && !mod->funcs.count(name)) {
                if (nargs > 1) {
                    // `print(a, b, c)` writes the values with a space between them, as the script VM does (design note
                    // 191): it is `print($"{a} {b} {c}")`, so each value is written as a hole of an interpolated string
                    auto text = std::make_unique<Expr>(MakeNode(ExprKind::Interp, e.kids[1]->line, e.kids[1]->col));
                    for (std::size_t i = 1; i < e.kids.size(); ++i) {
                        text->fieldNames.push_back(i == 1 ? "" : " ");
                        text->kids.push_back(std::move(e.kids[i]));
                        text->marks.push_back(FormatMarks{});
                    }
                    text->fieldNames.push_back("");
                    e.kids.resize(1);
                    e.kids.push_back(std::move(text));
                    nargs = 1;
                }
                if (nargs == 0) {
                    e.callee = printFn["PrintNewline"];
                    return voidT;
                }
                const Type* t = Check(*e.kids[1], nullptr);
                if (t->IsInt()) e.callee = printFn[t->isSigned ? "PrintI64" : "PrintU64"];
                else if (t->IsFloat()) e.callee = printFn[t == f32T ? "PrintF32" : "PrintF64"];
                else if (t->IsChar()) e.callee = printFn["PrintChar"];
                else if (t == boolT) e.callee = printFn["PrintBool"];
                else if (t == strT) e.callee = printFn["PrintStr"];
                else if (IsTextString(t)) {  // round E5: a string's bytes, through its view (no second string)
                    e.kids[1]->ty = t;
                    e.kids[1]->prechecked = true;
                    Require(*e.kids[1], t, strT);
                    e.callee = printFn["PrintStr"];
                }
                else if (IsDynamic(t)) {  // its JSON text (design note 62)
                    e.kids[1]->ty = t;
                    e.kids[1]->prechecked = true;
                    callee.text = "PrintDynamic";
                    callee.qual = "okay.dynamic";
                    return Call(e);
                }
                else if (HasText(t)) {  // round E3: its text (okay.core's Text, AppendText), as AppendText writes it
                    e.kids[1]->ty = t;
                    e.kids[1]->prechecked = true;
                    callee.text = "PrintText";
                    callee.qual = "okay.core";
                    return Call(e);
                }
                else FailAt("OS2002", *e.kids[1], "`print` takes a number, a bool, a char, a string_view, an enum, an array of "
                                                  "those, or a value whose type has Text (AppendText), found " + t->name);
                return voidT;
            }
            int fi = FindNamed(name, *mod, kFindFunc, callee.line, callee.col);
            if (fi >= 0) return CallFunction(e, fi, callee, name);
            if (mod->name == "okay.math") {  // okay.math's own calls of its intrinsics
                if (const Type* r = MathIntrinsic(e, name, callee)) return r;
            }
            if (const Type* t = Intrinsic(e, callee)) return t;
            if (const Type* t = TypeCallee(e, callee)) return t;
            DefaultUnseenField(name, callee.line, callee.col);
            if (name == "std") Fail("OS2102", callee.line, callee.col, OldLibraryMessage("std"));
            TopLevelVariable(name, callee.line, callee.col);
            if (poisoned_.count(name)) Poisoned();  // its declaration failed: said there (design note 117)
            FailMeant("OS2001", callee.line, callee.col, "unknown name `" + name + "`", name, NamesHere());
        }
        // callee is a field: a module member (sys.Syscall3) or a method (s.Length())
        if (QueryViewOp(callee.text) || QueryResultOp(callee.text))  // a query (round E6, X9): one loop
            if (const Type* q = QueryValue(e)) return q;
        Expr& base = *callee.kids[0];
        const std::string& member = callee.text;
        if (EnumInfo* en = EnumOfName(base)) {
            if (const Type* t = EnumMember(e, *en, nullptr, true)) return t;  // E.Cases(), E.FromValue(n) (round E3)
            return EnumCase(e, *en, nullptr, 1);
        }
        if (IsModuleAlias(base)) {  // a function of another module: it must be public
            const std::string path = mod->imports.at(base.text);
            if (path == "okay.meta") return MetaCall(e, member, callee);  // round E3: worked out while compiling
            ModScope& t = ScopeOf(path);
            auto fi = t.funcs.find(member);
            if (fi == t.funcs.end() && path == "okay.math") {
                if (const Type* r = MathIntrinsic(e, member, callee)) return r;
            }
            if (fi == t.funcs.end() && (t.structs.count(member) || t.aliases.count(member))) {
                // `sync.Shared<T>(v)`: another module's type made like a local one (its name kept qualified); also
                // through a type alias of that module (design note 116.3)
                std::string qualified = base.text + "." + member;
                callee.kind = ExprKind::Name;
                callee.text = qualified;
                callee.kids.clear();
                if (const Type* made = TypeCallee(e, callee)) return made;
            }
            if (fi == t.funcs.end()) {
                if (t.structs.count(member))
                    Fail("OS2001", callee.line, callee.col, "`" + base.text + "." + member + "` is a type, not a function");
                FailMeant("OS2001", callee.line, callee.col, "`" + base.text + "." + member + "` is not in " + path, member,
                          ModuleNames(t));
            }
            NeedPublic(P.funcs[static_cast<std::size_t>(fi->second)].decl->isPublic, member, t, callee.line, callee.col);
            return CallFunction(e, fi->second, callee, member);
        }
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
                if (target != native::Target::LinuxX64) TargetSyscall(*e.kids[1], full);
                e.builtin = kSyscall0 + n;
                return i64;
            }
            if ((member == "FramePointer" || member == "TraceTable") && mod->imports.at(base.text) == kArchModule) {
                // FramePointer: the frame pointer (rbp) of the function that calls it, the head of the chain the panic
                // routine walks. TraceTable: the function and line table the compiler writes into the executable
                // (design note 17).
                if (unsafeDepth == 0)
                    Fail("OS2009", callee.line, base.col, "calling `" + full + "` needs an `unsafe` block");
                if (nargs != 0)
                    Fail("OS2005", base.line, base.col, "`" + full + "` takes no arguments, got " + std::to_string(nargs));
                e.builtin = member == "FramePointer" ? kFramePointer : kTraceTable;
                return PtrTo(u64);
            }
            if (member == "ProcessArgs" && mod->imports.at(base.text) == kArchModule) {
                // ProcessArgs: two words, the argc and argv the start code gave main (System V AMD64 ABI 3.4.1; the
                // same on arm64), which main keeps when the program uses this (design note 27). 0 in an object.
                if (unsafeDepth == 0)
                    Fail("OS2009", callee.line, base.col, "calling `" + full + "` needs an `unsafe` block");
                if (nargs != 0)
                    Fail("OS2005", base.line, base.col, "`" + full + "` takes no arguments, got " + std::to_string(nargs));
                if (target == native::Target::WindowsX64)
                    Fail("OS2031", base.line, base.col,
                         "`" + full + "` has nothing on target windows-x64: Windows gives main no argc and argv (okay.os's "
                         "Args reads kernel32's GetCommandLineW there)");
                P.usesProcessArgs = true;
                e.builtin = kProcessArgs;
                return PtrTo(u64);
            }
            if (mod->imports.at(base.text) == kArchModule)
                if (const Type* r = ThreadIntrinsic(e, member, callee, full)) return r;
            Fail("OS2001", callee.line, callee.col, "`" + full + "` is not in " + mod->imports.at(base.text));
        }
        if (base.kind == ExprKind::Name && base.qual.empty() && Lookup(base.text) == -1 && VecType(base.text))
            return VecStatic(e, callee, VecType(base.text));
        const Type* bt = Check(base, nullptr);
        if (bt->kind != Type::Kind::Iface && bt->kind != Type::Kind::Param)  // round E3: what every value has
            if (const Type* r = ValueMethod(e, member, bt)) return r;
        if (bt->simd) return VecMethod(e, bt);
        if (member == "Compare" && (bt->IsInt() || bt->IsFloat() || bt->IsChar() || bt == strT)) {
            // core.Ordered's method on the built-in types (round E2): below 0, 0 or above 0
            if (nargs != 1)
                Fail("OS2005", callee.line, callee.col, "`Compare` takes 1 argument, got " + std::to_string(nargs));
            Require(*e.kids[1], Check(*e.kids[1], bt), bt);
            e.builtin = kValueCompare;
            return i32;
        }
        if ((bt == strT || IsTextString(bt)) && (member == "find" || member == "startsWith" || member == "endsWith"))
            Fail("OS2153", callee.line, callee.col,
                 "`" + member + "` is now `" + (member == "find" ? "Find" : member == "startsWith" ? "StartsWith" : "EndsWith") +
                     "`: okay.text's names, like every name of the library (round E5)");
        if (bt == strT && (member == "Find" || member == "StartsWith" || member == "EndsWith") && nargs == 1) {
            // okay.text's Find, StartsWith and EndsWith on a string_view: okay.core's helpers, called straight
            Require(*e.kids[1], Check(*e.kids[1], strT), strT);
            e.builtin = member == "Find" ? kStrFind : member == "StartsWith" ? kStrStarts : kStrEnds;
            return member == "Find" ? i64 : boolT;
        }
        if (bt->kind == Type::Kind::Slice && member == "Data") {  // round E8: a slice's first item, as string_view's
            if (nargs != 0) Fail("OS2005", callee.line, callee.col, "`Data` takes no arguments, got " + std::to_string(nargs));
            if (bt->readOnly && unsafeDepth == 0)
                Fail("OS2019", callee.line, callee.col, "the `Data` of a `" + bt->name + "` is taken only in `unsafe` code: "
                                                         "a pointer could change its items, and a read-only slice's items "
                                                         "are only read");
            e.builtin = kStrData;  // the pointer is the first word of both
            return PtrTo(bt->elem);
        }
        if (bt == strT && (member == "Length" || member == "Data")) {
            if (nargs != 0)
                Fail("OS2005", callee.line, callee.col, "`" + member + "` takes no arguments, got " + std::to_string(nargs));
            e.builtin = member == "Length" ? kStrLength : kStrData;
            return member == "Length" ? u64 : PtrTo(u8);
        }
        if (bt == strT)
            if (const Type* r = TextMethod(e, member, bt, callee)) return r;
        if (bt->kind == Type::Kind::Iface || bt->kind == Type::Kind::Param) return IfaceCall(e, bt);
        if (bt->kind == Type::Kind::Struct) {
            DefaultMember(base, member, callee.line, callee.col);
            const StructInfo& si = P.structs[static_cast<std::size_t>(bt->structId)];
            if (member == "constructor" || member == "destructor") {
                if (member == "destructor")
                    Fail("OS2045", callee.line, callee.col,
                         "the destructor runs by itself when the owner of the value ends; it is not called by hand");
                Fail("OS2045", callee.line, callee.col,
                     "the constructor runs when the value is made (`" + si.name + "(..)`); it is not called by hand");
            }
            // Init and Cleanup are the compiler's names of the constructor and the destructor, not methods to call.
            auto m = member == "Init" || member == "Cleanup" ? si.methods.end() : si.methods.find(member);
            if (m == si.methods.end()) {
                for (const FieldInfo& f : si.fields) {
                    if (f.name != member || (f.type->kind != Type::Kind::Func && f.type->kind != Type::Kind::CFunc)) continue;
                    base.prechecked = true;  // `s.f(args)`: the field's function value is called
                    const Type* ft = Check(callee, nullptr);
                    return CallValue(e, ft);
                }
                if (IsTextString(bt))  // okay.text's text tools on a string: on its view
                    if (const Type* r = TextMethod(e, member, bt, callee)) return r;
                if (HasAccessor(si, member, true))
                    Fail("OS2198", callee.line, callee.col, "`" + member + "` is a property of " + si.name +
                                                                ": read it without parentheses (`x." + member + "`)");
                FailMeant("OS2010", callee.line, callee.col, si.name + " has no method `" + member + "`", member,
                          MemberNames(si, false, true));
            }
            int mid = m->second;
            NameArgs(e, ParamsOf(*P.funcs[static_cast<std::size_t>(mid)].decl), P.funcs[static_cast<std::size_t>(mid)].display,
                     callee.line, callee.col);  // design note 75
            nargs = e.kids.size() - 1;
            std::vector<const Type*> pre;
            if (P.funcs[static_cast<std::size_t>(mid)].isGeneric) {  // round E6 (X10): a method's own type parameters
                mid = GenericCall(e, mid, callee, P.funcs[static_cast<std::size_t>(mid)].display, pre, true);
            } else if (!callee.typeArgs.empty()) {
                Fail("OS2056", callee.line, callee.col, "`" + P.funcs[static_cast<std::size_t>(mid)].display +
                                                            "` takes no type arguments");
            }
            const FuncInfo& g = P.funcs[static_cast<std::size_t>(mid)];
            NeedMethod(bt->structId, g, callee.line, callee.col);  // design note 75
            if (g.isUnsafe && unsafeDepth == 0)
                Fail("OS2009", callee.line, callee.col, "calling the unsafe method `" + g.display + "` needs an `unsafe` block");
            if (nargs > g.decl->params.size() || nargs < RequiredArgs(g, 1))
                Fail("OS2005", callee.line, callee.col,
                     "`" + g.display + "` takes " + ArgCount(g, 1) + ", got " + std::to_string(nargs));
            FillDefaults(e, g, 1);
            ParamMode mode = g.modes[0];
            if (mode == ParamMode::Ref) {
                // `ref this`: the method changes the value it is called on, so that must be changeable storage (or a
                // new value, which is changed and then cleaned up)
                if (!IsTemporary(base)) {
                    int root = Changeable(base);
                    if (root >= 0 && base.kind == ExprKind::Name) fn->vars[static_cast<std::size_t>(root)].addrTaken = true;
                    ChangedPlace(base, root, base.line, base.col);
                }
            }
            e.thisMode = static_cast<int>(mode);
            Args(e, g, 1, callee, pre.empty() ? nullptr : &pre);
            Consume(base, mode == ParamMode::Own);
            ExclusiveCheck(e, mode == ParamMode::Ref ? &base : nullptr);
            ViewCallCheck(e, g, 1);
            mid = Specialize(e, mid, 1);  // round E6 (X12)
            e.callee = mid;
            return P.funcs[static_cast<std::size_t>(mid)].result;
        }
        Fail("OS2010", callee.line, callee.col, bt->name + " has no method `" + member + "`");
    }

    // How a checked value is used (design note 3.1 rules 1 and 2): `move` when it goes to a new owner (a variable,
    // an `own` parameter, a field of a new struct or case, a result), else it is only lent. Only values that need
    // cleanup are tracked (the others are copied). A new value that is only lent is cleaned up when its statement ends
    // (dropAfter); a variable's value that moves is no longer its (moveFrom); a value that is only lent, or lives in a
    // field, an element or a place a call lends, cannot move: its owner keeps it.
    void Consume(Expr& e, bool move) {
        if (e.boxTo) e.boxOwn = move;  // given away: the interface value owns it; only lent: it looks at it
        const Type* t = e.ty;
        if (!t || t == voidT) return;
        if (!NeedsCleanup(t)) {
            // a value that holds a lock (design note 22.1) is never copied: taking it from a place moves it, as a
            // value that needs cleanup (`var b = a` leaves `a` moved; a field, a module variable or a borrow refuse it)
            if (!move || !HoldsLock(t) || IsTemporary(e) || e.builtin == kEnumMake) return;
        }
        if (t->isClass && move && !IsTemporary(e) && e.builtin != kEnumMake && !RawRoot(e)) {
            // A class reference is shared (design note 38): taking one from a place copies it and adds one to the count.
            // It moves only out of a variable of this function's own that ends anyway: `return x`, or `own x` written at
            // the call (then x cannot be read again until it is set again).
            bool moves = false;
            if (e.kind == ExprKind::Name && e.var >= 0 && (returning_ || e.ownArg)) {
                const VarInfo& v = fn->vars[static_cast<std::size_t>(e.var)];
                moves = !v.borrowed && !v.isRef && !v.ownCopy && !v.lentToClosure && !v.borrowingClosure;
            }
            if (!moves) {
                e.retain = true;
                return;
            }
        }
        if (move && e.kind == ExprKind::Lambda && e.borrowing)
            FailAt("OS2064", e, "this lambda borrows " + CapturedNames(e) + ": it can only be passed to a parameter "
                                "or kept in a local variable, not kept longer (write `own (..) => ..` to keep copies)");
        if (IsTemporary(e) || e.builtin == kEnumMake) {
            if (!move) e.dropAfter = true;
            return;
        }
        if (!move) return;
        if (e.kind == ExprKind::Name && e.var >= 0) {
            VarInfo& v = fn->vars[static_cast<std::size_t>(e.var)];
            if (v.borrowingClosure)
                FailAt("OS2064", e, "`" + e.text + "` holds a lambda that borrows names: it cannot move out of this "
                                    "function's variables (write `own (..) => ..` to keep copies)");
            if (v.lentToClosure)
                FailAt("OS2064", e, "`" + e.text + "` is borrowed by the lambda kept on line " + std::to_string(v.lentToClosure) +
                                    ": its value cannot move out while that lambda may still use it");
            if (v.frozenAt)
                FailAt("OS2057", e, "`" + e.text + "` is walked by the `foreach` on line " + std::to_string(v.frozenAt) +
                                        ": its value cannot move out inside that loop");
            if (v.borrowed)
                FailAt("OS2057", e, "`" + e.text + "` is only lent here (" +
                                        (v.isParam ? std::string("a parameter without `own`") : std::string("a `foreach` or `match` name")) +
                                        "): its value cannot move out of it");
            if (!deferSets_.empty() || !defers_.empty()) DeferMoveCheck(e.var, e.line, e.col, false);
            e.moveFrom = true;
            v.everMoved = true;
            MarkMoved(e.var, e.line, e.col);
            ChangedRoot(e.var, e.line, e.col);
            return;
        }
        if (RawRoot(e)) return;  // behind a pointer in `unsafe` code: the bytes are copied, the code answers for them
        if (!NeedsCleanup(t))  // it holds a lock (design note 22.1)
            FailAt("OS2058", e, A(t->name) + " holds a lock, so it is never copied, and it cannot move out of " +
                                    (e.kind == ExprKind::Name ? "a module variable" : "a field, an element or a place a call lends") +
                                    ": use it where it is, or lend it (a plain or `ref` parameter takes the value itself)");
        if (e.kind == ExprKind::Name)
            FailAt("OS2058", e, "`" + e.text + "` is a module variable: its value cannot move out of it");
        FailAt("OS2058", e, "" + A(t->name) + " cannot move out of a field, an element or a place a call lends: it stays "
                            "with its owner (put another value in its place, or call a method that takes it out" +
                            std::string(IsDynamic(t) ? "; `.Copy()` makes a new dynamic with the same contents" : "") + ")");
    }
    static bool RawRoot(const Expr& e) { return BehindRawPointer(e); }
    // `return e` in a function with a `ref` result: e must be a place inside a parameter that the caller lent (a
    // `ref` one when the result may be changed through; a read one is enough otherwise, for an aggregate, which is
    // passed by its address), or behind a pointer in `unsafe` code, or such a place lent by another call of this kind
    // on one of those. Anything else (a local, a new value) is gone when the function returns.
    void RefResultPlace(const Expr& e, const Expr& shown) {
        const Expr* r = &e;
        while (r->kind == ExprKind::Field || (r->kind == ExprKind::Index && r->kids[0]->ty &&
                                              (r->kids[0]->ty->kind == Type::Kind::Array || r->kids[0]->ty->kind == Type::Kind::Slice)))
            r = r->kids[0].get();
        if (RawRoot(*r)) return;
        if (r->kind == ExprKind::Call && r->refPlace) {
            const FuncInfo& g = P.funcs[static_cast<std::size_t>(r->callee)];
            if (g.refChangeable && !fn->refChangeable)
                FailAt("OS2061", shown, "`" + fn->display + "` has no `ref` parameter, so its result is only read: it "
                                        "cannot hand on a place lent to be changed");
            const Expr* first = r->kids[0]->kind == ExprKind::Field && g.methodOf >= 0 ? r->kids[0]->kids[0].get()
                                : r->kids.size() > 1 ? r->kids[1].get() : nullptr;
            if (!first) FailAt("OS2061", shown, "a `ref` result must be a place inside a parameter");
            RefResultPlace(*first, shown);
            return;
        }
        if (r->kind == ExprKind::Name && r->var >= 0) {
            const VarInfo& v = fn->vars[static_cast<std::size_t>(r->var)];
            if (v.isParam && v.mode == ParamMode::Ref) return;
            if (v.isParam && v.mode == ParamMode::Read && v.type->IsAggregate()) {
                if (fn->refChangeable)
                    FailAt("OS2061", shown, "`" + v.name + "` is only lent to read, but this function's `ref` result may be "
                                            "changed through (it has a `ref` parameter)");
                return;
            }
            FailAt("OS2061", shown, "`" + v.name + "` " +
                                        (v.isParam ? std::string("is passed in a register or taken with `own`: it ends with the call")
                                                   : std::string("is a local: it ends when the function returns")) +
                                        ", so a `ref` result cannot point into it");
        }
        FailAt("OS2061", shown, "a `ref` result must be a place inside a parameter (or behind a pointer in `unsafe` code)");
    }

    // `E.Case` (with `call` 0: e is the Field) or `E.Case(args)` (with `call` 1: e is the Call): a plain enum's
    // case is a constant; a case with data is made from the arguments, which move into it.
    const Type* EnumCase(Expr& e, EnumInfo& tmpl, const Type* want, int call) {
        Expr& field = call ? *e.kids[0] : e;
        EnumInfo* enp = &tmpl;
        std::vector<const Type*> pre;
        if (tmpl.isGeneric) {
            // `Option<int>.Some(3)`, or the type arguments from where the value goes or from the case's values
            int templ = tmpl.type->enumId;
            const Expr& base = *field.kids[0];
            std::vector<const Type*> targs;
            if (!base.typeArgs.empty()) {
                targs = TypeArgsOf(e, base, tmpl.decl->typeParams, {}, 0, ScopeOf(tmpl.module), tmpl.name, pre);
            } else if (want && want->kind == Type::Kind::Enum && P.enums[static_cast<std::size_t>(want->enumId)].templ == templ) {
                targs = P.enums[static_cast<std::size_t>(want->enumId)].targs;
            } else {
                const VariantDecl* vd = nullptr;
                for (const VariantDecl& v : tmpl.decl->variants)
                    if (v.name == field.text) vd = &v;
                std::vector<const TypeRef*> params;
                if (vd)
                    for (const FieldDecl& f : vd->fields) params.push_back(f.type.get());
                if (!call)
                    Fail("OS2053", field.line, field.col,
                         "cannot tell what `" + ParamList(tmpl.decl->typeParams) + "` is for `" + tmpl.name + "." + field.text +
                             "`: write " + tmpl.name + "<" + ParamList(tmpl.decl->typeParams) + ">." + field.text);
                Expr shown;
                shown.line = field.line;
                shown.col = field.col;
                targs = TypeArgsOf(e, shown, tmpl.decl->typeParams, params, 0, ScopeOf(tmpl.module), tmpl.name, pre);
            }
            enp = &P.enums[static_cast<std::size_t>(InstEnum(templ, targs)->enumId)];
        }
        EnumInfo& en = *enp;
        LayoutEnum(en.type->enumId);
        int vi = VariantIndex(en, field.text);
        if (vi < 0)
            FailMeant("OS2010", field.line, field.col, en.name + " has no case `" + field.text + "` (its cases: " + CaseList(en) + ")",
                      field.text, CaseNames(en));
        const VariantInfo& v = en.variants[static_cast<std::size_t>(vi)];
        std::size_t nargs = call ? e.kids.size() - 1 : 0;
        if (!call && !v.fields.empty())
            Fail("OS2005", field.line, field.col,
                 "`" + en.name + "." + v.name + "` carries " + Plural(v.fields.size(), "value") + ": write " + en.name + "." +
                     v.name + "(..)");
        if (call && v.fields.empty())
            Fail("OS2005", field.line, field.col, "`" + en.name + "." + v.name + "` carries no values: leave the ( ) out");
        if (call && nargs != v.fields.size())
            Fail("OS2005", field.line, field.col,
                 "`" + en.name + "." + v.name + "` carries " + Plural(v.fields.size(), "value") + ", got " + std::to_string(nargs));
        for (std::size_t i = 0; i < nargs; ++i) {
            Expr& a = *e.kids[i + 1];
            if (a.refArg || a.ownArg) FailAt("OS2048", a, "an enum case takes its values as they are: leave `ref`/`own` out");
            const Type* done = i < pre.size() ? pre[i] : nullptr;
            Require(a, done ? done : Check(a, v.fields[i].type), v.fields[i].type);
            Consume(a, true);
        }
        e.variant = vi;
        field.variant = vi;
        if (!en.type->payload) {
            e.isConst = true;
            e.value = v.value;
        } else {
            e.builtin = kEnumMake;
        }
        e.ty = en.type;
        return en.type;
    }

    static bool IsTemporary(const Expr& e) {
        return (e.kind == ExprKind::Call && !e.refPlace) || e.kind == ExprKind::StructLit || e.kind == ExprKind::ArrayLit ||
               e.kind == ExprKind::IfExpr || e.kind == ExprKind::MatchExpr || e.kind == ExprKind::Coalesce ||
               e.kind == ExprKind::With ||  // round E1: a new value made of the branch's or the fields' values
               e.kind == ExprKind::Interp ||  // round E5: $"..", a new string
               e.kind == ExprKind::Query ||   // round E6: a query's result, a new value
               e.kind == ExprKind::Await ||   // design note 73: a task's result, moved out of its block
               e.kind == ExprKind::Lambda || (e.kind == ExprKind::Name && e.builtin == kFuncName) ||
               e.weakField ||  // a `weak` field read is a new `T?` (design note 38)
               (e.kind == ExprKind::Cast && e.ty && e.ty->kind == Type::Kind::Enum && e.ty->payload);  // `x as C`: a new C?
    }

    // The arguments of a call of `g`, from its parameter `first` on (1 for a method: 0 is `this`): their modes, types,
    // and what moves.
    void Args(Expr& e, const FuncInfo& g, std::size_t first, const Expr& callee,
              const std::vector<const Type*>* pre = nullptr) {
        std::size_t nargs = e.kids.size() - 1;
        for (std::size_t i = 0; i < nargs; ++i) {
            Expr& arg = *e.kids[i + 1];
            if (first + i >= g.params.size()) {  // after the named parameters of a C function with `...`
                VarArg(arg);
                continue;
            }
            const Type* pt = g.params[first + i];
            ParamMode mode = g.modes[first + i];
            const Type* done = pre && i < pre->size() ? (*pre)[i] : nullptr;  // already checked (type inference)
            if (arg.defaultArg) {
                CheckOutside(arg, pt, g.module, &g.tbind);
                Consume(arg, mode == ParamMode::Own);
                continue;
            }
            if (mode == ParamMode::Ref) {
                if (!arg.refArg)
                    FailAt("OS2048", arg, "`" + g.display + "` changes this argument: write `ref` before it");
                const Type* at = done ? done : Check(arg, nullptr);
                if (arg.weakField)
                    FailAt("OS2096", arg, "a `weak` field cannot be lent with `ref`: it is read as a new " + at->name +
                                              " (set it with `=`)");
                if (at != pt)
                    FailAt("OS2002", arg, "expected " + pt->name + ", found " + at->name +
                                              " (a `ref` argument has exactly the parameter's type)");
                if (!IsTemporary(arg)) {
                    int root = Changeable(arg);
                    if (root >= 0 && arg.kind == ExprKind::Name) fn->vars[static_cast<std::size_t>(root)].addrTaken = true;
                    ChangedPlace(arg, root, arg.line, arg.col);
                }
                continue;
            }
            if (arg.refArg) FailAt("OS2048", arg, "this parameter of `" + g.display + "` is not `ref`: leave `ref` out");
            if (arg.ownArg && mode != ParamMode::Own)
                FailAt("OS2048", arg, "this parameter of `" + g.display + "` is not `own`: leave `own` out");
            // A text literal given to a `Map<string, V>`'s method where a `string` is wanted (a key, or a value of
            // `Map<string, string>`): the `string` made from it, as `okayscript script` reads `m["key"]` (design note 215)
            if (!done && arg.kind == ExprKind::Str && IsTextString(pt) && g.methodOf >= 0 &&
                IsMapStruct(g.methodOf)) {
                auto lit = std::make_unique<Expr>(std::move(arg));
                Expr made = MakeNode(ExprKind::Call, lit->line, lit->col);
                made.kids.push_back(MetaLiteral(ExprKind::Name, *lit, "string"));
                made.kids.push_back(std::move(lit));
                arg = std::move(made);
            }
            Require(arg, done ? done : Check(arg, pt), pt);
            Consume(arg, mode == ParamMode::Own);
        }
        (void)callee;
    }

    // An argument a C function with `...` takes after its named ones (design note 40): C's default argument
    // promotions are made by the call (a float goes as a double; a whole number, bool or char narrower than 32 bits as an
    // int, which its register already holds extended). Aggregates have no C meaning there.
    void VarArg(Expr& arg) {
        if (arg.refArg || arg.ownArg) FailAt("OS2048", arg, "an argument after a C function's named ones is passed as a value: "
                                                            "leave `ref` and `own` out");
        // A whole-number literal is an int if it fits, else the first of long and unsigned long that holds it (as a C constant).
        const Type* t = nullptr;
        if (IsLiteralConst(arg)) {
            i128 v = Eval(arg, i64);
            t = Fits(v, i32) ? i32 : Fits(v, i64) ? i64 : u64;
            ConstAt(arg, t);
        } else {
            t = Check(arg, nullptr);
        }
        if (t == voidT || !(t->IsInt() || t->IsFloat() || t->IsChar() || t->IsPlainEnum() ||
                            t->kind == Type::Kind::Bool || t->kind == Type::Kind::Ptr))
            FailAt("OS2040", arg, "an argument for a C function's `...` is a number, bool, char, plain enum or pointer, "
                                  "found " + t->name);
        if (t == f32T) Require(arg, t, f64T);  // C passes a float as a double
        Consume(arg, false);
    }

    // ---- making values of a type: `T()` and `T(args)`
    // Whether a T may start as all zero bytes (`T()` without an Init): numbers, bools, chars, strs and pointers;
    // arrays and structs of those; an enum whose zero tag is a case. A struct with an Init method is made only by it.
    bool Zeroable(const Type* t, std::string& why) {
        switch (t->kind) {
        case Type::Kind::Array: return Zeroable(t->elem, why);
        case Type::Kind::Struct: {
            const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
            if (t->isClass) {
                why = "" + A(si.name) + " always refers to an object: give it one (" + si.name + "(..)), or write " + si.name +
                      "? for one that may be none";
                return false;
            }
            if (si.methods.count("Init") && !FindAttr(si.decl->attrs, kAttrZeroable)) {
                why = si.name + " is made by its constructor: write " + si.name + "(..) with the constructor's arguments";
                return false;
            }
            return FieldsZeroable(si, why);
        }
        case Type::Kind::Weak: return true;  // none
        case Type::Kind::Enum: {
            const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
            if (t->payload) {
                for (const FieldInfo& f : en.variants[0].fields)
                    if (!Zeroable(f.type, why)) return false;
                return true;
            }
            for (const VariantInfo& v : en.variants)
                if (v.value == 0) return true;
            why = "no case of " + en.name + " is 0";
            return false;
        }
        case Type::Kind::Slice: why = "a slice"; return false;
        case Type::Kind::Func: why = "a function value has no zero (it must name a function or be a lambda)"; return false;
        case Type::Kind::CFunc: why = "a C function pointer has no zero (it must name a C function)"; return false;
        case Type::Kind::Iface: why = "an interface value has no zero (it must hold a struct)"; return false;
        case Type::Kind::Param: why = "a type parameter's zero is not known"; return false;
        default: return true;
        }
    }
    // A new object of class t is made here (design note 38): its starting values are compiled, and the heap is used.
    void MakesObject(const Type* t) {
        P.usesClasses = true;
        UseStructInits(P.structs[static_cast<std::size_t>(t->structId)]);
    }
    // Every class that is laid out gets the function that cleans up and frees one of its objects when its strong count
    // reaches zero (design note 38; the lowering writes its body), and the program uses okay.mem's Alloc and Free.
    void ClassDrop(int sid) {
        StructInfo& si = P.structs[static_cast<std::size_t>(sid)];
        if (P.classDrop.count(sid)) return;
        const ModScope& mem = ScopeOf("okay.mem");
        P.memAlloc = mem.funcs.at("Alloc");
        P.memFree = mem.funcs.at("Free");
        FuncInfo d;
        d.name = si.name + " object cleanup";
        d.module = si.module;
        d.file = ScopeOf(si.module).file;
        d.decl = nullptr;
        d.display = d.name;
        d.symbol = UniqueSymbol(si.module + "." + si.name + ".$drop");
        d.result = voidT;
        d.classDropOf = sid;
        d.checked = true;
        P.classDrop[sid] = static_cast<int>(P.funcs.size());
        P.funcs.push_back(std::move(d));
    }
    // The fields of a new value start as zeros, then their starting values (`$init`): a class reference with a
    // starting value is set there (design note 38); the other fields must allow zeros.
    bool FieldsZeroable(const StructInfo& si, std::string& why) {
        for (std::size_t k = 0; k < si.fields.size(); ++k)
            if (!(si.decl->fields[k].init && si.fields[k].type->isClass) && !Zeroable(si.fields[k].type, why)) return false;
        return true;
    }
    // `callee(args)` where callee names a type (a struct, an enum, a type parameter, a primitive): a new value.
    // ---- SIMD vectors (design note 61). A vector type is a 16-byte array of 2 to 16 lanes (Type::simd) with operators
    // and methods that work on every lane at once; the lowering turns them into OkayCodegen's vector instructions.
    std::map<std::string, const Type*> vecTypes_;
    // The vector type named `n` (f32x4, i32x4, ...), or null when `n` names none.
    const Type* VecType(const std::string& n) {
        auto it = vecTypes_.find(n);
        if (it != vecTypes_.end()) return it->second;
        static const char* const kNames[] = {"f32x4", "f64x2", "i8x16", "u8x16", "i16x8", "u16x8", "i32x4", "u32x4",
                                             "i64x2", "u64x2"};
        const Type* lanes[] = {f32T, f64T, i8, u8, i16, u16, i32, u32, i64, u64};
        for (std::size_t i = 0; i < 10; ++i) {
            if (n != kNames[i]) continue;
            const Type* el = lanes[i];
            Type* t = const_cast<Type*>(Make(Type::Kind::Array, n, 16, el->align));
            t->elem = el;
            t->count = 16 / el->size;
            t->simd = true;
            vecTypes_[n] = t;
            return t;
        }
        return nullptr;
    }
    // The mask a compare of t's lanes gives: the signed integer vector of the same lane width.
    const Type* VecMask(const Type* t) {
        switch (t->elem->size) {
        case 1: return VecType("i8x16");
        case 2: return VecType("i16x8");
        case 4: return VecType("i32x4");
        default: return VecType("i64x2");
        }
    }
    static bool VecFloat(const Type* t) { return t->elem->IsFloat(); }
    // The arguments of a vector operation: each one checked as `want` (a vector or a lane type) and required to be it.
    void VecArgs(Expr& e, std::size_t first, const std::vector<const Type*>& want, const std::string& what, const Expr& at) {
        if (e.kids.size() - first != want.size())
            Fail("OS2005", at.line, at.col, "`" + what + "` takes " + Plural(want.size(), "argument") + ", got " +
                                                std::to_string(e.kids.size() - first));
        for (std::size_t i = 0; i < want.size(); ++i) {
            Expr& a = *e.kids[first + i];
            const Type* t = Check(a, want[i]);
            if (t != want[i] && !(want[i]->IsInt() && t->IsInt()) && !(want[i]->IsFloat() && t->IsFloat()))
                FailAt("OS2002", a, "`" + what + "` expected " + want[i]->name + ", found " + t->name);
            if (want[i]->IsInt() || want[i]->IsFloat()) Require(a, t, want[i]);
            Consume(a, false);
        }
    }
    // `T()`, `T(x)` or `T(l0, .., ln)`.
    const Type* VecMake(Expr& e, const Expr& callee, const Type* t) {
        e.builtin = kVecMake;
        e.made = t;
        const std::size_t nargs = e.kids.size() - 1;
        if (nargs != 0 && nargs != 1 && nargs != static_cast<std::size_t>(t->count))
            Fail("OS2005", callee.line, callee.col,
                 "`" + t->name + "(..)` takes no arguments (zeros), 1 (every lane) or " + std::to_string(t->count) +
                     " (the lanes), got " + std::to_string(nargs));
        VecArgs(e, 1, std::vector<const Type*>(nargs, t->elem), t->name, callee);
        return t;
    }
    // A source or destination of Load and Store: an array or slice of the lane type.
    void VecMemory(Expr& a, const Type* t, const std::string& what, bool write) {
        const Type* at = Check(a, nullptr);
        if ((at->kind != Type::Kind::Array && at->kind != Type::Kind::Slice) || at->simd || at->elem != t->elem)
            FailAt("OS2002", a, "`" + what + "` needs an array or a slice of " + t->elem->name + ", found " + at->name);
        if (write && at->kind == Type::Kind::Array) Changeable(a);
        if (at->kind == Type::Kind::Array && at->count < t->count)
            FailAt("OS2023", a, at->name + " has fewer than the " + std::to_string(t->count) + " lanes of " + t->name);
        Consume(a, false);
    }
    void VecIndex(Expr& ix, const Expr& mem, const Type* t) {
        const Type* it = Check(ix, IsLiteralConst(ix) ? i64 : nullptr);
        if (!it->IsInt()) FailAt("OS2002", ix, "expected an integer, found " + it->name);
        if (ix.isConst && (ix.value < 0 || (mem.ty->kind == Type::Kind::Array && ix.value + t->count > mem.ty->count)))
            FailAt("OS2023", ix, "the lanes " + Dec(ix.value) + " to " + Dec(ix.value + t->count - 1) + " are out of range" +
                                     (mem.ty->kind == Type::Kind::Array ? " for " + mem.ty->name : std::string()));
    }
    // `T.Load(src, i)` and `T.FromBits(v)`: calls on the vector type itself.
    const Type* VecStatic(Expr& e, const Expr& callee, const Type* t) {
        const std::string& member = callee.text;
        e.made = t;
        const std::size_t nargs = e.kids.size() - 1;
        if (member == "Load") {
            if (nargs != 2)
                Fail("OS2005", callee.line, callee.col, "`" + t->name + ".Load` takes 2 arguments (an array or slice and an "
                                                        "index), got " + std::to_string(nargs));
            VecMemory(*e.kids[1], t, t->name + ".Load", false);
            VecIndex(*e.kids[2], *e.kids[1], t);
            e.builtin = kVecLoad;
            return t;
        }
        if (member == "FromBits") {
            if (nargs != 1)
                Fail("OS2005", callee.line, callee.col, "`" + t->name + ".FromBits` takes 1 argument, got " + std::to_string(nargs));
            const Type* from = Check(*e.kids[1], nullptr);
            if (!from->simd) FailAt("OS2002", *e.kids[1], "`" + t->name + ".FromBits` takes a vector, found " + from->name);
            Consume(*e.kids[1], false);
            e.builtin = kVecFromBits;
            return t;
        }
        Fail("OS2010", callee.line, callee.col, t->name + " has no function `" + member + "` (on the type: Load, FromBits)");
    }
    // `v.Method(..)` on a vector.
    const Type* VecMethod(Expr& e, const Type* t) {
        Expr& callee = *e.kids[0];
        const std::string& m = callee.text;
        const bool fl = VecFloat(t), uns = !fl && !t->elem->isSigned;
        Consume(*callee.kids[0], false);
        e.builtin = kVecOp;
        e.made = t;
        auto needInt = [&]() {
            if (fl) Fail("OS2010", callee.line, callee.col, "`" + m + "` is for integer vectors, not " + t->name);
        };
        auto needFloat = [&]() {
            if (!fl) Fail("OS2010", callee.line, callee.col, "`" + m + "` is for float vectors, not " + t->name);
        };
        static const std::map<std::string, int> compares = {{"Equal", kVEq},   {"NotEqual", kVNe},     {"Less", kVLt},
                                                            {"LessOrEqual", kVLe}, {"Greater", kVGt}, {"GreaterOrEqual", kVGe}};
        auto c = compares.find(m);
        if (c != compares.end()) {
            VecArgs(e, 1, {t}, m, callee);
            e.vecOp = c->second;
            return VecMask(t);
        }
        if (m == "Min" || m == "Max" || m == "AndNot") {
            if (m == "AndNot") needInt();
            VecArgs(e, 1, {t}, m, callee);
            e.vecOp = m == "Min" ? kVMin : m == "Max" ? kVMax : kVAndNot;
            return t;
        }
        if (m == "Abs" || m == "Sqrt" || m == "Not" || m == "Sum" || m == "Any" || m == "All") {
            if (m == "Sqrt") needFloat();
            if (m == "Not" || m == "Any" || m == "All") needInt();
            VecArgs(e, 1, {}, m, callee);
            e.vecOp = m == "Abs" ? kVAbs : m == "Sqrt" ? kVSqrt : m == "Not" ? kVNot : m == "Sum" ? kVSum : m == "Any" ? kVAny : kVAll;
            if (m == "Sum") return t->elem;
            if (m == "Any" || m == "All") return boolT;
            return t;
        }
        if (m == "Select") {
            needInt();
            if (e.kids.size() != 3)
                Fail("OS2005", callee.line, callee.col, "`Select` takes 2 arguments (the lanes where the mask is set, the "
                                                        "others), got " + std::to_string(e.kids.size() - 1));
            const Type* a = Check(*e.kids[1], nullptr);
            if (!a->simd || a->elem->size != t->elem->size)
                FailAt("OS2002", *e.kids[1], "`Select` on " + t->name + " picks from vectors of " + std::to_string(t->elem->size) +
                                                 "-byte lanes, found " + a->name);
            Consume(*e.kids[1], false);
            VecArgs(e, 2, {a}, m, callee);
            e.vecOp = kVSelect;
            e.made = a;
            return a;
        }
        if (m == "Shuffle" || m == "ShuffleWith") {
            const bool with = m == "ShuffleWith";
            const std::size_t first = with ? 2 : 1;
            if (e.kids.size() != first + static_cast<std::size_t>(t->count))
                Fail("OS2005", callee.line, callee.col,
                     "`" + m + "` on " + t->name + " takes " + (with ? "a vector and " : "") + std::to_string(t->count) +
                         " lane numbers, got " + std::to_string(e.kids.size() - 1) + " arguments");
            if (with) {  // the second vector, then the lane numbers (checked below)
                const Type* bt = Check(*e.kids[1], t);
                if (bt != t) FailAt("OS2002", *e.kids[1], "`ShuffleWith` expected " + t->name + ", found " + bt->name);
                Consume(*e.kids[1], false);
            }
            const long long limit = with ? 2 * t->count : t->count;
            e.vecPick.clear();
            for (std::size_t i = first; i < e.kids.size(); ++i) {
                Expr& k = *e.kids[i];
                const Type* kt = Check(k, IsLiteralConst(k) ? i64 : nullptr);
                if (!kt->IsInt() || !k.isConst)
                    FailAt("OS2002", k, "a lane number of `" + m + "` must be an integer constant");
                if (k.value < 0 || k.value >= limit)
                    FailAt("OS2023", k, "the lane number " + Dec(k.value) + " is out of range (0 to " + std::to_string(limit - 1) +
                                            (with ? ": the first vector's lanes, then the second's" : "") + ")");
                e.vecPick.push_back(static_cast<int>(k.value));
            }
            e.vecOp = kVShuffle;
            return t;
        }
        // conversions between the integer and float vectors of one lane width
        struct Conv { const char* name; const char* from1; const char* from2; const char* to; int op; };
        static const Conv convs[] = {{"ToF32x4", "i32x4", "u32x4", "f32x4", kVToFloat},
                                     {"ToI32x4", "f32x4", "f32x4", "i32x4", kVToInt},
                                     {"ToF64x2", "i64x2", "i64x2", "f64x2", kVToFloat},
                                     {"ToI64x2", "f64x2", "f64x2", "i64x2", kVToInt}};
        for (const Conv& cv : convs) {
            if (m != cv.name) continue;
            if (t->name != cv.from1 && t->name != cv.from2)
                Fail("OS2010", callee.line, callee.col,
                     "`" + m + "` converts " + cv.from1 + (std::string(cv.from1) != cv.from2 ? std::string(" or ") + cv.from2 : "") +
                         ", not " + t->name + " (convert to a vector of the same lane width; `T.FromBits` keeps the bits)");
            VecArgs(e, 1, {}, m, callee);
            e.vecOp = cv.op;
            return VecType(cv.to);
        }
        if (m == "Store") {
            if (e.kids.size() != 3)
                Fail("OS2005", callee.line, callee.col, "`Store` takes 2 arguments (an array or slice and an index), got " +
                                                        std::to_string(e.kids.size() - 1));
            VecMemory(*e.kids[1], t, "Store", true);
            VecIndex(*e.kids[2], *e.kids[1], t);
            e.builtin = kVecStore;
            return voidT;
        }
        (void)uns;
        Fail("OS2010", callee.line, callee.col,
             t->name + " has no method `" + m + "` (vectors have Equal, NotEqual, Less, LessOrEqual, Greater, GreaterOrEqual, "
                       "Select, Any, All, Min, Max, Abs, Sqrt, Sum, Not, AndNot, Shuffle, ShuffleWith, Store and the To "
                       "conversions)");
    }
    // An operator with a vector on its left (null when the left side is not a vector: then it is checked already and
    // marked prechecked, as the rest of Binary expects).
    const Type* VecBinary(Expr& e, const Type* want) {
        Expr& l = *e.kids[0];
        Expr& r = *e.kids[1];
        const std::string& op = e.op;
        const bool cmp = op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=";
        const bool shift = op == "<<" || op == ">>";
        if (IsAnyLiteral(l)) return nullptr;
        const Type* lt = Check(l, cmp ? nullptr : shift ? (want && want->IsInt() ? want : nullptr) : want);
        if (!lt->simd) {
            l.prechecked = true;
            return nullptr;
        }
        const bool fl = VecFloat(lt);
        Consume(l, false);
        e.builtin = kVecOp;
        e.made = lt;
        if (shift) {
            if (fl) Fail("OS2012", e.line, e.col, "`" + op + "` needs an integer vector, found " + lt->name);
            const Type* b = Check(r, IsLiteralConst(r) ? i64 : nullptr);
            if (!b->IsInt()) FailAt("OS2002", r, "`" + op + "` on " + lt->name + " shifts every lane by an integer, found " + b->name);
            if (r.isConst && (r.value < 0 || r.value >= lt->elem->size * 8))
                FailAt("OS2015", r, "shift by " + Dec(r.value) + " is past the width of the " + lt->elem->name + " lanes of " + lt->name);
            e.vecOp = op == "<<" ? kVShl : kVShr;
            return lt;
        }
        const Type* rt = Check(r, lt);
        if (rt != lt) Fail("OS2012", e.line, e.col, "`" + op + "` needs two " + lt->name + " values, found " + lt->name + " and " + rt->name);
        Consume(r, false);
        if (cmp) {
            if (op == "==" || op == "!=") {
                e.vecOp = op == "==" ? kVSame : kVDiffer;
                return boolT;
            }
            static const std::map<std::string, std::string> named = {{"<", "Less"}, {"<=", "LessOrEqual"}, {">", "Greater"},
                                                                     {">=", "GreaterOrEqual"}};
            Fail("OS2012", e.line, e.col, "`" + op + "` does not order " + lt->name + " values: a." + named.at(op) +
                                              "(b) compares them lane by lane (a mask)");
        }
        if (op == "+") e.vecOp = kVAdd;
        else if (op == "-") e.vecOp = kVSub;
        else if (op == "*") e.vecOp = kVMul;
        else if (op == "/" && fl) e.vecOp = kVDiv;
        else if (op == "&" && !fl) e.vecOp = kVAnd;
        else if (op == "|" && !fl) e.vecOp = kVOr;
        else if (op == "^" && !fl) e.vecOp = kVXor;
        else if (op == "/")
            Fail("OS2012", e.line, e.col, "`/` is for float vectors: " + lt->name + " has no lane by lane division");
        else if (fl && (op == "&" || op == "|" || op == "^"))
            Fail("OS2012", e.line, e.col, "`" + op + "` is for integer vectors: " + lt->name + " has float lanes (`T.FromBits` " +
                                              "gives an integer vector of the same bits)");
        else
            Fail("OS2012", e.line, e.col, "`" + op + "` is not an operator of " + lt->name);
        return lt;
    }

    const Type* TypeCallee(Expr& e, Expr& callee) {
        const std::string& name = callee.text;
        std::vector<const Type*> pre;
        const Type* t = nullptr;
        int sid = FindNamed(name, *mod, kFindStruct, callee.line, callee.col);
        if (sid >= 0 && P.structs[static_cast<std::size_t>(sid)].isGeneric && callee.typeArgs.empty()) {
            // `Box(5)`: the type arguments from the constructor's parameters
            const StructInfo& tp = P.structs[static_cast<std::size_t>(sid)];
            const FuncDecl* init = nullptr;
            for (const FuncDecl& m : tp.decl->methods)
                if (m.name == "Init") init = &m;
            if (!init && e.kids.size() == 1)
                Fail("OS2053", callee.line, callee.col, "cannot tell what `" + ParamList(tp.decl->typeParams) + "` is for `" +
                                                            tp.name + "`: write " + tp.name + "<" + ParamList(tp.decl->typeParams) + ">()");
            std::vector<const TypeRef*> params;
            std::size_t needed = 0;
            if (init) NameArgs(e, ParamsOf(*init), tp.name + ".constructor", callee.line, callee.col);  // design note 75
            if (init) {
                for (const Param& p : init->params) {
                    params.push_back(p.type.get());
                    if (!p.def && needed == params.size() - 1) needed = params.size();
                }
            } else if (!e.argNames.empty()) {  // `Pair(first: 1, second: "a")` (design note 75): each named field's type
                for (std::size_t i = 0; i + 1 < e.kids.size(); ++i) {
                    const std::string n = i < e.argNames.size() ? e.argNames[i] : std::string();
                    const TypeRef* ft = nullptr;
                    for (std::size_t k = 0; k < tp.decl->fields.size(); ++k)
                        if (n.empty() ? k == i : tp.decl->fields[k].name == n) ft = tp.decl->fields[k].type.get();
                    if (!ft) NamedFieldArgs(e, tp, callee);  // its message
                    params.push_back(ft);
                }
            } else {  // `Pair(1, "a")` made from the fields (round E1, X3): their types say what the arguments are
                for (const FieldDecl& fd : tp.decl->fields) params.push_back(fd.type.get());
                needed = 0;
                if (e.kids.size() - 1 < params.size()) params.resize(e.kids.size() - 1);
            }
            if (e.kids.size() - 1 > params.size() || e.kids.size() - 1 < needed)
                Fail("OS2005", callee.line, callee.col,
                     (init ? "the constructor of `" + tp.name + "` takes " : "`" + tp.name + "(..)` is made from its fields and takes at most ") +
                         Plural(params.size(), "argument") + ", got " + std::to_string(e.kids.size() - 1));
            std::vector<const Type*> targs = TypeArgsOf(e, callee, tp.decl->typeParams, params, 0, ScopeOf(tp.module), tp.name, pre);
            instLine_ = callee.line;
            instCol_ = callee.col;
            t = InstStruct(sid, targs);
        } else {
            TypeRef r;
            r.kind = TypeRef::Kind::Named;
            r.name = name;
            r.line = callee.line;
            r.col = callee.col;
            r.args = CloneTypes(callee.typeArgs);
            bool known = sid >= 0 || FindNamed(name, *mod, kFindEnum, callee.line, callee.col) >= 0 || (bind && bind->count(name)) ||
                         FindAlias(name, *mod, callee.line, callee.col) >= 0;  // `Many<int>()`, `Id(5)` through an alias
            // the primitive types (a multi-word name is one token: `unsigned int(5)`), and the old names, which Resolve
            // refuses with the new spelling (OS2100)
            static const std::set<std::string> prims = {"signed char", "short", "int", "long", "unsigned char", "unsigned short",
                                                        "unsigned int", "unsigned long", "bool", "float", "double", "char",
                                                        "string_view", "i8", "i16", "i32", "i64", "isize", "u8", "u16", "u32",
                                                        "u64", "usize", "f32", "f64", "str", "sbyte", "byte", "uint", "ulong",
                                                        "ushort", "signed", "unsigned"};
            if (!known && !prims.count(name) && name.find(' ') == std::string::npos && !VecType(name)) return nullptr;
            t = Resolve(r, *mod);
            if (t->simd) return VecMake(e, callee, t);
        }
        e.builtin = kMake;
        e.made = t;
        UseInits(t);
        if (t->isClass) MakesObject(t);
        std::size_t nargs = e.kids.size() - 1;
        if (t->kind == Type::Kind::Struct) {
            const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
            auto init = si.methods.find("Init");
            if (init != si.methods.end()) {
                const FuncInfo& g = P.funcs[static_cast<std::size_t>(init->second)];
                NeedMethod(t->structId, g, callee.line, callee.col);  // design note 75
                NameArgs(e, ParamsOf(*g.decl), g.display, callee.line, callee.col);
                nargs = e.kids.size() - 1;
                if (nargs > g.decl->params.size() || nargs < RequiredArgs(g, 1))
                    Fail("OS2005", callee.line, callee.col,
                         "`" + g.display + "` takes " + ArgCount(g, 1) + ", got " + std::to_string(nargs));
                FillDefaults(e, g, 1);
                if (g.isUnsafe && unsafeDepth == 0)
                    Fail("OS2009", callee.line, callee.col, "calling the unsafe method `" + g.display + "` needs an `unsafe` block");
                Args(e, g, 1, callee, &pre);
                ExclusiveCheck(e, nullptr);
                ViewCallCheck(e, g, 1);
                e.callee = init->second;
                return t;
            }
        }
        if (nargs != 0 && t->kind == Type::Kind::Struct) return MadeFromFields(e, callee, t, pre);  // round E1 (X3)
        if (nargs != 0)
            Fail("OS2005", callee.line, callee.col, "`" + t->name + "()` makes a value that starts as zeros and takes no arguments");
        std::string why;
        if (t->isClass) {  // a new object: zeros, then the field starting values (design note 38)
            if (!FieldsZeroable(P.structs[static_cast<std::size_t>(t->structId)], why))
                Fail("OS2054", callee.line, callee.col, "the fields of a new " + t->name + " cannot start as zeros: " + why +
                                                            " (give the field a starting value, or " + t->name + " a constructor)");
            return t;
        }
        if (!Zeroable(t, why)) Fail("OS2054", callee.line, callee.col, t->name + " cannot start as zeros: " + why);
        if (!t->IsAggregate()) {  // a number, bool, char, plain enum or pointer: the constant 0
            e.isConst = true;
            e.value = 0;
            e.fvalue = 0;
        }
        return t;
    }

    // ---- threads (design note 5 and 30): the thread intrinsics of okay.arch.linux_x64, `spawn`, and the checks that
    // keep data races out of safe code (Transferable, Shareable, module variables that threads reach).
    ModScope* FindScope(const std::string& module) {
        for (ModScope& ms : mods)
            if (ms.name == module) return &ms;
        return nullptr;
    }
    // "okay.sync.Atomic" for an instance of okay.sync's Atomic<T>, "" for any type that is not a library struct.
    std::string StdTemplate(const Type* t) const {
        if (t->kind != Type::Kind::Struct) return "";
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        const StructInfo& tp = si.templ >= 0 ? P.structs[static_cast<std::size_t>(si.templ)] : si;
        if (!IsLibraryModule(tp.module)) return "";
        return tp.module + "." + tp.name;
    }
    std::vector<const Type*> TypeArgsOfStruct(const Type* t) const {
        return P.structs[static_cast<std::size_t>(t->structId)].targs;
    }
    // A value of an atomic type: a whole number, bool, char, plain enum or raw pointer of 1, 2, 4 or 8 bytes.
    static bool AtomicType(const Type* t) {
        bool kind = t->IsInt() || t->kind == Type::Kind::Bool || t->IsChar() || t->IsPlainEnum() || t->kind == Type::Kind::Ptr;
        return kind && (t->size == 1 || t->size == 2 || t->size == 4 || t->size == 8);
    }
    // Transferable (design note 5): may move to another thread. `why` says what is in the way.
    std::set<const Type*> visiting_;
    bool Transferable(const Type* t, std::string& why) { return ThreadSafe(t, why, false); }
    // Shareable: several threads may read it at once (okay.sync.Shared<T> hands out read-only borrows of its T).
    bool Shareable(const Type* t, std::string& why) { return ThreadSafe(t, why, true); }
    bool ThreadSafe(const Type* t, std::string& why, bool shared) {
        switch (t->kind) {
        case Type::Kind::Int: case Type::Kind::Bool: case Type::Kind::Float: case Type::Kind::Char: return true;
        case Type::Kind::Void: return true;
        case Type::Kind::Str:
            if (scopedViews_) return true;  // design note 71: TaskShareable
            why = "a string_view may point into a string that ends while the thread runs (send a string, or a literal \"...\")";
            return false;
        case Type::Kind::Ptr:
            why = "a raw pointer (" + t->name + ") is not checked across threads";
            return false;
        case Type::Kind::Slice:
            if (scopedViews_) return ThreadSafe(t->elem, why, shared);
            why = "a slice (" + t->name + ") borrows an array";
            return false;
        case Type::Kind::Array: return ThreadSafe(t->elem, why, shared);
        case Type::Kind::Weak: return ThreadSafe(t->elem, why, shared);
        case Type::Kind::Func:  // design note 71: a lambda goes to threads only where the checker sees what it uses
            why = "a function value may use names of the function that made it, which another thread cannot see safely "
                  "(give the lambda to thread.Gather, thread.Each or Tasks.Start, or write `spawn () => ..`)";
            return false;
        case Type::Kind::CFunc: return true;  // a C function pointer: code only
        case Type::Kind::Param: return true;  // a generic body checked against its constraints: decided per instance
        case Type::Kind::Iface: return IfaceThreadSafe(t, why, shared);
        default: break;
        }
        if (t->isClass) {  // design note 38: only a shareable class counts its references with atomic operations
            if (t->shareable) return true;  // its fields were checked when it was laid out
            why = t->name + " is a class whose reference count is not atomic: write `shareable class " +
                  P.structs[static_cast<std::size_t>(t->structId)].name + "` to use its objects from several threads";
            return false;
        }
        if (visiting_.count(t)) return true;  // a recursive type (through a Box): decided by its other parts
        visiting_.insert(t);
        struct Leave {
            std::set<const Type*>& s;
            const Type* t;
            ~Leave() { s.erase(t); }
        } leave{visiting_, t};
        if (t->kind == Type::Kind::Enum) {
            if (!t->payload) return true;
            LayoutEnum(t->enumId);
            for (const VariantInfo& v : P.enums[static_cast<std::size_t>(t->enumId)].variants)
                for (const FieldInfo& f : v.fields)
                    if (!ThreadSafe(f.type, why, shared)) {
                        why = "case " + v.name + " holds " + A(f.type->name) + ": " + why;
                        return false;
                    }
            return true;
        }
        const std::string tn = StdTemplate(t);
        // The standard library's promises (its raw pointers are owned, or the type synchronizes itself).
        if (tn == "okay.sync.Atomic" || tn == "okay.sync.Mutex" || tn == "okay.sync.Channel" || tn == "okay.sync.Shared" ||
            tn == "okay.sync.RwLock" || SyncWord(tn))
            return true;  // what they hold was checked when the type was made (InstStruct)
        if (tn == "okay.thread.Tasks") {
            why = "a Scope's Tasks start threads from the Scope's own lambda only";
            return false;
        }
        if (tn == "okay.thread.Handle") {
            if (shared) {
                why = "a thread's Handle is joined by its one owner";
                return false;
            }
            return true;
        }
        if (tn == "okay.mem.Box" || tn == "okay.collections.List" || tn == "okay.collections.Map" || tn == "okay.text.string") {
            for (const Type* a : TypeArgsOfStruct(t))
                if (!ThreadSafe(a, why, shared)) {
                    why = t->name + " holds " + a->name + ": " + why;
                    return false;
                }
            return true;
        }
        Layout(t->structId);
        for (const FieldInfo& f : P.structs[static_cast<std::size_t>(t->structId)].fields)
            if (!ThreadSafe(f.type, why, shared)) {
                why = "its field `" + f.name + "` is " + A(f.type->name) + ": " + why;
                return false;
            }
        return true;
    }
    // CRASH-1 (design note 30.6): an interface value may hold any type that implements the interface, so it is
    // Transferable (Shareable) only when every implementing type in the program is. An implementation the checker
    // meets later (a generic instance, an `extend`) is checked against the uses recorded here (ImplementsThreadUse).
    std::map<int, int> ifaceThreadUse_;  // interface -> 1 Transferable needed, 2 Shareable needed (both: 3)
    bool IfaceThreadSafe(const Type* t, std::string& why, bool shared) {
        if (t->ifaceId < 0) return true;
        ifaceThreadUse_[t->ifaceId] |= shared ? 2 : 1;
        if (visiting_.count(t)) return true;
        visiting_.insert(t);
        struct Leave {
            std::set<const Type*>& s;
            const Type* t;
            ~Leave() { s.erase(t); }
        } leave{visiting_, t};
        for (std::size_t i = 0; i < P.structs.size(); ++i) {
            const StructInfo& si = P.structs[i];
            if (si.isGeneric || !si.type) continue;
            if (std::find(si.implements.begin(), si.implements.end(), t->ifaceId) == si.implements.end()) continue;
            if (!ThreadSafe(si.type, why, shared)) {
                why = t->name + " is implemented by " + si.name + " (" + why + ")";
                return false;
            }
        }
        return true;
    }
    // A struct now implements interfaces whose values already go to other threads: it must be as safe as they need.
    void ImplementsThreadUse(int sid) {
        const StructInfo& si = P.structs[static_cast<std::size_t>(sid)];
        if (si.isGeneric || !si.type || !si.decl) return;
        for (int iface : si.implements) {
            auto u = ifaceThreadUse_.find(iface);
            if (u == ifaceThreadUse_.end()) continue;
            for (int need : {1, 2}) {
                if (!(u->second & need)) continue;
                std::string why;
                if (!ThreadSafe(si.type, why, need == 2))
                    Fail(need == 2 ? "OS2083" : "OS2082", si.decl->line, si.decl->col,
                         si.name + " implements " + P.ifaces[static_cast<std::size_t>(iface)].name +
                             ", whose values go to other threads, but " + si.name + " is not " +
                             (need == 2 ? "Shareable" : "Transferable") + ": " + why);
            }
        }
    }
    // okay.sync's types that are only words changed with atomic operations (2026-12-05): Once, WaitGroup, Condition.
    static bool SyncWord(const std::string& tn) {
        return tn == "okay.sync.Once" || tn == "okay.sync.WaitGroup" || tn == "okay.sync.Condition";
    }
    // A module variable that threads may use without a data race: an Atomic, a Mutex, an RwLock, a Once, a WaitGroup,
    // a Condition, or arrays and structs of them.
    bool SyncGlobal(const Type* t) {
        if (t->kind == Type::Kind::Array) return SyncGlobal(t->elem);
        if (t->kind != Type::Kind::Struct) return false;
        const std::string tn = StdTemplate(t);
        if (tn == "okay.sync.Atomic" || tn == "okay.sync.Mutex" || tn == "okay.sync.RwLock" || SyncWord(tn)) return true;
        if (!tn.empty()) return false;
        Layout(t->structId);
        const auto& fs = P.structs[static_cast<std::size_t>(t->structId)].fields;
        for (const FieldInfo& f : fs)
            if (!SyncGlobal(f.type)) return false;
        return !fs.empty();
    }
    // Making an instance of okay.sync's Atomic, Mutex, Channel or Shared checks what it may hold.
    int instLine_ = 0, instCol_ = 0;
    void CheckSyncInstance(const std::string& tn, const std::vector<const Type*>& args) {
        if (args.size() != 1) return;
        const Type* a = args[0];
        std::string why;
        if (tn == "okay.sync.Atomic" && !AtomicType(a))
            Fail("OS2086", instLine_, instCol_,
                 "Atomic<" + a->name + ">: an Atomic holds a whole number, bool, char, plain enum or raw pointer of 1, 2, 4 "
                 "or 8 bytes (use a Mutex for anything else)");
        if ((tn == "okay.sync.Mutex" || tn == "okay.sync.Channel") && !Transferable(a, why))
            Fail("OS2082", instLine_, instCol_,
                 tn.substr(tn.rfind('.') + 1) + "<" + a->name + ">: what it holds goes from one thread to another, and " + A(a->name) +
                     " cannot: " + why);
        if (tn == "okay.sync.Shared" && !Shareable(a, why))
            Fail("OS2083", instLine_, instCol_,
                 "Shared<" + a->name + ">: several threads read what it holds at once, and " + A(a->name) + " cannot be "
                 "shared: " + why);
        // an RwLock's readers read what it holds at once, and its writers change it from any thread (2026-12-05)
        if (tn == "okay.sync.RwLock" && !Transferable(a, why))
            Fail("OS2082", instLine_, instCol_,
                 "RwLock<" + a->name + ">: what it holds is changed by one thread after another, and " + A(a->name) +
                     " cannot: " + why);
        if (tn == "okay.sync.RwLock" && !Shareable(a, why))
            Fail("OS2083", instLine_, instCol_,
                 "RwLock<" + a->name + ">: several threads read what it holds at once, and " + A(a->name) + " cannot be "
                 "shared: " + why);
    }

    // The thread intrinsics of okay.arch.linux_x64 (all need `unsafe`), or null when `member` is not one.
    const Type* ThreadIntrinsic(Expr& e, const std::string& member, const Expr& callee, const std::string& full) {
        static const std::map<std::string, int> kinds = {
            {"AtomicLoad", kAtomicLoad},         {"AtomicStore", kAtomicStore},
            {"AtomicStoreRelease", kAtomicStoreRelease}, {"AtomicExchange", kAtomicExchange},
            {"AtomicCompareExchange", kAtomicCas}, {"AtomicAdd", kAtomicAdd},
            {"AtomicFence", kAtomicFence},       {"SpinHint", kSpinHint},
            {"ThreadPointer", kThreadPointer},   {"SetThreadPointer", kSetThreadPointer},
            {"StartThread", kStartThread},       {"EndThread", kEndThread},
            {"OnWindows", kOnWindows},           {"ThreadLocalImage", kTlsImage},
            {"ThreadLocalSize", kTlsSize},       {"ThreadsUsed", kThreadsUsed}};
        auto k = kinds.find(member);
        if (k == kinds.end()) return nullptr;
        if (unsafeDepth == 0) Fail("OS2009", callee.line, callee.col, "calling `" + full + "` needs an `unsafe` block");
        std::size_t nargs = e.kids.size() - 1;
        auto args = [&](std::size_t n) {
            if (nargs != n)
                Fail("OS2005", callee.line, callee.col, "`" + full + "` takes " + Plural(n, "argument") + ", got " + std::to_string(nargs));
        };
        e.builtin = k->second;
        const int b = k->second;
        if (b >= kAtomicLoad && b <= kAtomicAdd) {
            const std::size_t n = b == kAtomicLoad ? 1 : b == kAtomicCas ? 3 : 2;
            args(n);
            const Type* pt = Check(*e.kids[1], nullptr);
            if (pt->kind != Type::Kind::Ptr || !AtomicType(pt->elem))
                FailAt("OS2086", *e.kids[1], "`" + full + "` takes a pointer to a whole number, bool, char, plain enum or "
                                             "pointer of 1, 2, 4 or 8 bytes, found " + pt->name);
            const Type* t = pt->elem;
            if (b == kAtomicAdd && !t->IsInt())
                FailAt("OS2086", *e.kids[1], "`" + full + "` adds whole numbers, found " + pt->name);
            for (std::size_t i = 2; i <= n; ++i) Require(*e.kids[i], Check(*e.kids[i], t), t);
            e.made = t;
            return b == kAtomicStore || b == kAtomicStoreRelease ? voidT : t;
        }
        if (b == kAtomicFence || b == kSpinHint) {
            args(0);
            return voidT;
        }
        // In an object for a C or C++ program (design note 96) the C library owns the thread pointer and, on Linux, makes
        // the threads (okay.thread calls pthread_create there): its own thread pointer cannot be set, and a thread
        // cloned or ended behind its back would have no C library state. Windows' CreateThread and ExitThread are fine.
        // (--freestanding, design note 123: refused after lowering instead, as a use of the operating system)
        if (P.objectMode && !P.freestanding && (b == kSetThreadPointer ||
                             ((b == kStartThread || b == kEndThread) && target != native::Target::WindowsX64)))
            Fail("OS2087", callee.line, callee.col,
                 "`" + full + "` is not for an object for a C or C++ program (--emit obj): the C library owns the thread "
                 "pointer and the threads there (okay.thread starts threads through it)");
        if (b == kThreadPointer || b == kTlsImage || b == kTlsSize) {
            args(0);
            return u64;
        }
        if (b == kThreadsUsed) {  // known only after the whole program is checked: Lower writes the constant
            args(0);
            return boolT;
        }
        if (b == kOnWindows) {
            args(0);
            e.isConst = true;
            e.value = target == native::Target::WindowsX64 ? 1 : 0;
            return boolT;
        }
        if (b == kSetThreadPointer || b == kEndThread) {
            args(1);
            Require(*e.kids[1], Check(*e.kids[1], u64), u64);
            P.usesThreads = true;
            return voidT;
        }
        // StartThread(entry, block, stack top, tid word address): the new thread's id (Linux) or 1 (Windows), or -errno
        args(4);
        for (std::size_t i = 1; i <= 4; ++i) Require(*e.kids[i], Check(*e.kids[i], u64), u64);
        P.usesThreads = true;
        return i64;
    }

    // `spawn F(args)`: F runs on a new thread with its own copies of the arguments; the value is a
    // okay.thread.Handle<R> whose Join() gives F's result (design note 5; section 30).
    const Type* Spawn(Expr& e) {
        Expr& callee = *e.kids[0];
        ModScope* ts = FindScope("okay.thread");
        if (!ts || !ts->structs.count("Handle"))
            Fail("OS2080", e.line, e.col, "`spawn` needs `import okay.thread` (its Handle is the value of a spawn)");
        const Type* r = Call(e);
        if (e.callee < 0 || e.builtin != kNoBuiltin)
            Fail("OS2080", callee.line, callee.col, "`spawn` takes a call of a function of the program: spawn Worker(x)");
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        if (g.decl && g.decl->isAsync)  // design note 73
            Fail("OS2207", callee.line, callee.col, "`" + g.display + "` is an async function: call it without `spawn` "
                                                    "(its task runs on okay.async's worker threads)");
        if (g.error)
            Fail("OS2095", callee.line, callee.col,
                 "`" + g.display + "` throws " + g.error->name + ", and a thread has no caller to pass it to: spawn a "
                 "function that catches it");
        if (g.methodOf >= 0)
            Fail("OS2080", callee.line, callee.col,
                 "`spawn` of a method is not done yet: write a function that takes the value with `own`");
        if (g.cAbi || g.isExtern)
            Fail("OS2080", callee.line, callee.col, "`spawn` of a C function is not done");
        if (g.refResult)
            Fail("OS2081", callee.line, callee.col,
                 "`" + g.display + "` returns a `ref` place; a thread's result cannot borrow anything");
        for (std::size_t i = 0; i < g.params.size(); ++i) {
            const Type* pt = g.params[i];
            const std::string pname = g.vars[i].name;
            const Expr& arg = *e.kids[i + 1];
            if (g.modes[i] == ParamMode::Ref)
                FailAt("OS2081", arg, "`spawn` cannot lend `" + pname + "` to another thread (`ref` parameter of " +
                                          g.display + "): give the thread its own value with `own`, or share it through "
                                          "okay.sync");
            // design note 71: okay.thread's structured calls lend their lambda to the threads they join (the checker
            // checked the lambda where it was written: ThreadLambda)
            if (g.modes[i] == ParamMode::Read && pt->kind == Type::Kind::Func && unsafeDepth > 0 && mod && mod->name == "okay.thread")
                continue;
            if (g.modes[i] == ParamMode::Read && (NeedsCleanup(pt) || HoldsLock(pt)))
                FailAt("OS2081", arg, "`" + pname + "` of " + g.display + " borrows " + A(pt->name) +
                                          ", and a borrow cannot go to another thread: take it with `own " + pt->name + " " +
                                          pname + "`");
            if (pt == strT && arg.kind == ExprKind::Str) continue;  // a literal lives as long as the program
            if (pt->kind == Type::Kind::Func && arg.kind == ExprKind::Lambda && arg.owning && arg.callee >= 0) {
                // `spawn () => ..` (design note 71): the lambda keeps its own copies of what it uses, which go with it
                for (const auto& c : arg.kids) {
                    std::string why;
                    if (c && c->ty && !Transferable(c->ty, why))
                        FailAt("OS2082", *c, "the lambda `spawn` runs uses `" + c->text + "`, and " + A(c->ty->name) +
                                                 " cannot go to another thread: " + why);
                }
                spawnAt_.push_back({arg.callee, fn ? fn->file : mod->file, e.line, "`spawn () => ..`"});
                continue;
            }
            std::string why;
            if (!Transferable(pt, why))
                FailAt("OS2082", arg, "" + A(pt->name) + " cannot go to another thread (`" + pname + "` of " + g.display +
                                          "): " + why);
        }
        std::string why;
        if (r != voidT && !Transferable(r, why))
            Fail("OS2082", callee.line, callee.col,
                 "the result of " + g.display + ", " + A(r->name) + ", cannot come back from another thread: " + why);
        const Type* res = r;
        if (r == voidT) {
            int n = ts->structs.count("NoResult") ? ts->structs.at("NoResult") : -1;
            if (n < 0) Fail("OS2001", e.line, e.col, "okay.thread has no NoResult");
            res = P.structs[static_cast<std::size_t>(n)].type;
        }
        for (const char* n : {"SpawnBlock", "SpawnStart", "ThreadEnter", "ThreadLeave"}) {
            auto f = ts->funcs.find(n);
            if (f == ts->funcs.end()) Fail("OS2001", e.line, e.col, std::string("okay.thread has no ") + n);
            P.funcs[static_cast<std::size_t>(f->second)].used = true;
            P.threadFn[n] = f->second;
        }
        instLine_ = e.line;
        instCol_ = e.col;
        const Type* h = InstStruct(ts->structs.at("Handle"), {res});
        if (std::find(P.spawns.begin(), P.spawns.end(), e.callee) == P.spawns.end()) P.spawns.push_back(e.callee);
        spawnAt_.push_back({e.callee, fn ? fn->file : mod->file, e.line, ""});
        P.usesThreads = true;
        e.builtin = kSpawn;
        e.made = res;
        return h;
    }
    // ---- async and await (design note 73). Codes OS2200 to OS2209.
    std::set<int> asyncRoots_;        // async functions already made roots of the race walk
    const Expr* awaitAt_ = nullptr;   // the one `await` the statement being checked may be (its whole value)
    const Expr* discardAt_ = nullptr; // the value of the expression statement being checked (it is thrown away)
    // Where a statement may hold an `await`: as a statement, a variable's value, the value of `=` or of `return`.
    static const Expr* AwaitSlot(const Stmt& s) {
        const Expr* e = nullptr;
        if (s.kind == StmtKind::ExprStmt || s.kind == StmtKind::Return || s.kind == StmtKind::VarDecl ||
            (s.kind == StmtKind::Assign && s.op == "="))
            e = s.expr.get();
        return e && e->kind == ExprKind::Await ? e : nullptr;
    }
    ModScope* AsyncScope() {
        ModScope* as = FindScope("okay.async");
        return as && as->structs.count("Task") && as->structs.count("TaskThrows") && as->structs.count("Nothing") ? as : nullptr;
    }
    void AsyncUses(ModScope& as, std::initializer_list<const char*> names, const Expr& e) {
        for (const char* n : names) {
            auto f = as.funcs.find(n);
            if (f == as.funcs.end()) Fail("OS2001", e.line, e.col, std::string("okay.async has no ") + n);
            P.funcs[static_cast<std::size_t>(f->second)].used = true;
            P.asyncFn[n] = f->second;
        }
    }
    // What an async function's task may take and give: it runs on okay.async's worker threads and outlives the call, so
    // every argument moves into it (no `ref`, no borrow of something that needs cleanup) and must be Transferable, and
    // so must its result.
    void AsyncDecl(FuncInfo& f) {
        const FuncDecl& d = *f.decl;
        if (f.symbol == "main" || d.generated)
            Fail("OS2201", d.line, d.col, "`main` cannot be async: it starts the program's tasks and waits for them "
                                          "(call an async function and `Wait()` for its task)");
        if (f.refResult) Fail("OS2205", d.line, d.col, "an async function cannot return a `ref` place: its task outlives the call");
        const std::size_t off = f.methodOf >= 0 ? 1 : 0;
        for (std::size_t i = off; i < f.params.size(); ++i) {
            const Param& p = d.params[i - off];
            const Type* t = f.params[i];
            if (f.modes[i] == ParamMode::Ref)
                Fail("OS2205", p.line, p.col, "`" + p.name + "` is a `ref` parameter, and an async function's task outlives "
                                              "the call that lends it: take the value with `own`");
            if (f.modes[i] == ParamMode::Read && (NeedsCleanup(t) || HoldsLock(t)))
                Fail("OS2205", p.line, p.col, "`" + p.name + "` borrows " + A(t->name) + ", and an async function's task "
                                              "outlives the call that lends it: take it with `own " + t->name + " " + p.name + "`");
            std::string why;
            if (!Transferable(t, why))
                Fail("OS2206", p.line, p.col, A(t->name) + " cannot go to an async function (`" + p.name + "`): its task "
                                              "runs on okay.async's worker threads, and " + why);
        }
        std::string why;
        if (f.result != voidT && !Transferable(f.result, why)) {
            const TypeRef& r = *d.result;
            Fail("OS2206", r.line, r.col, "the result of " + f.display + ", " + A(f.result->name) + ", cannot come back "
                                          "from okay.async's worker threads: " + why);
        }
    }
    // A call of an async function gives its Task (TaskThrows when it throws) at once; the task is on the run queue.
    const Type* AsyncCall(Expr& e, const Type* r) {
        if (e.builtin != kNoBuiltin || e.callee < 0) return r;
        FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        if (!g.decl || !g.decl->isAsync) return r;
        ModScope* as = AsyncScope();
        if (!as) FailAt("OS2200", e, "calling an `async function` needs `import okay.async` (its Task is the value of the call)");
        if (&e == discardAt_ && g.error)
            FailAt("OS2209", e, "`" + g.display + "` can fail with " + g.error->name + ", and its task is thrown away here, "
                                "so the error would be lost: keep the task and `try await` it (or `try t.Wait()`)");
        AsyncUses(*as, {"NewTask", "Start", "AwaitReady", "FreeTask"}, e);
        const Type* res = r == voidT ? P.structs[static_cast<std::size_t>(as->structs.at("Nothing"))].type : r;
        instLine_ = e.line;
        instCol_ = e.col;
        const Type* task = g.error ? InstStruct(as->structs.at("TaskThrows"), {res, g.error})
                                   : InstStruct(as->structs.at("Task"), {res});
        if (asyncRoots_.insert(e.callee).second) spawnAt_.push_back({e.callee, fn ? fn->file : mod->file, e.line, "async"});
        P.usesThreads = true;
        e.builtin = kAsyncCall;
        e.made = res;
        return task;
    }
    // `await t` (in an async function, standing on its own): t's result once its task has ended; t is used up.
    const Type* Await(Expr& e) {
        if (!fn || !fn->decl || !fn->decl->isAsync || fn->isLambda)
            FailAt("OS2202", e, "`await` is only inside an `async function` (elsewhere `t.Wait()` waits for a task, "
                                "and this thread sleeps meanwhile)");
        if (&e != awaitAt_)
            FailAt("OS2203", e, "`await` stands on its own: as a statement (`await t`), a variable's value (`var x = await "
                                "t`), the value of `=` (`x = await t`) or of `return` (put the rest on a line of its own)");
        awaitAt_ = nullptr;
        Expr& t = *e.kids[0];
        const Type* tt = Check(t, nullptr);
        ModScope* as = AsyncScope();
        const Type* res = nullptr;
        const Type* err = nullptr;
        if (as && tt && tt->kind == Type::Kind::Struct && tt->structId >= 0) {
            const StructInfo& si = P.structs[static_cast<std::size_t>(tt->structId)];
            if (si.templ == as->structs.at("Task")) {
                res = si.targs[0];
            } else if (si.templ == as->structs.at("TaskThrows")) {
                res = si.targs[0];
                err = si.targs[1];
            }
        }
        if (!res)
            FailAt("OS2204", t, "`await` takes a task (the value of a call of an async function, or async.Delay(ms)), not " +
                                    A(tt ? tt->name : std::string("this")));
        Consume(t, true);
        AsyncUses(*as, {"AwaitReady", "FreeTask"}, e);
        e.made = err;
        return res == P.structs[static_cast<std::size_t>(as->structs.at("Nothing"))].type ? voidT : res;
    }
    // What happens to the error of an awaited task that can fail: `try await t` passes it on, `await t catch v` gives v
    // instead (OS2090, as for a call).
    void AwaitError(Expr& e, const Type* t) {
        const Type* err = e.made;
        if (!err) {
            if (e.tryKind)
                FailAt("OS2094", e, "this task cannot fail (its async function does not throw): remove `" +
                                        std::string(e.tryKind == 1 ? "try" : "catch") + "`");
            return;
        }
        if (e.tryKind == 0)
            FailAt("OS2090", e, "the task can fail with " + err->name + ", and the error cannot be ignored: write `try await "
                                "t` to pass it on, or `await t catch value` to use a value instead");
        if (e.tryKind == 1) {
            PassError(err, e.line, e.col, "the awaited task", &e);
            return;
        }
        if (e.orElse->kind == ExprKind::Leave) {
            e.orElse->ty = t;
            Flow before = flow;
            LeaveCheck(*e.orElse);
            flow = before;
            return;
        }
        if (t == voidT)
            FailAt("OS2090", *e.orElse, "the task gives no value, so `catch` has none to give instead: put the `await` in "
                                        "`try { } catch (" + err->name + " e) { }`");
        Expr& d = *e.orElse;
        Require(d, Check(d, t), t);
        Consume(d, true);
    }

    struct SpawnAt {
        int callee, file, line;
        std::string what;  // design note 71: "thread.Gather" (..) for a lambda okay.thread runs; "" for `spawn F(..)`
    };
    std::vector<SpawnAt> spawnAt_;

    // After every body is checked: the thread-local variables get their places in each thread's block, and every
    // function a spawned thread can reach is searched for module variables it uses without synchronization.
    void ThreadsDone() {
        int off = 0;
        for (GlobalInfo& g : P.globals) {
            if (!g.decl->isThreadLocal) continue;
            int a = g.type->align > 0 ? g.type->align : 1;
            off = (off + a - 1) / a * a;
            g.tlsOffset = off;
            off += g.type->size > 0 ? g.type->size : 1;
            P.usesThreads = true;
        }
        // An object (design note 96): each threadlocal variable is a thread-local item of its own (.tdata, .tls$) that the
        // C library copies for every thread; nothing of it is in the thread's block.
        P.tlsSize = P.objectMode ? 0 : (off + 15) / 16 * 16;
        if (P.usesThreads && !P.cleanupGlobals.empty()) {  // main's end would clean up what a thread may still use
            const GlobalInfo& g = P.globals[static_cast<std::size_t>(P.cleanupGlobals[0])];
            Fail("OS2060", g.decl->line, g.decl->col,
                 "a module variable holding a " + P.enums[static_cast<std::size_t>(g.type->enumId)].targs[0]->name +
                     "? is not done yet in a program that starts threads: "
                 "keep it in a function");
        }
        if (spawnAt_.empty()) return;
        std::map<int, std::size_t> from;  // function -> the spawn that reaches it first
        std::vector<int> work;
        for (std::size_t i = 0; i < spawnAt_.size(); ++i)
            if (!from.count(spawnAt_[i].callee)) {
                from[spawnAt_[i].callee] = i;
                work.push_back(spawnAt_[i].callee);
            }
        while (!work.empty()) {
            int f = work.back();
            work.pop_back();
            const FuncInfo& fi = P.funcs[static_cast<std::size_t>(f)];
            if (!fi.decl || !fi.decl->body) continue;
            std::vector<int> callees;
            InFile(fi.file, [&] { RaceWalk(*fi.decl->body, fi, fi.isUnsafe ? 1 : 0, spawnAt_[from[f]], callees); });
            for (const VarInfo& v : fi.vars) DropCallees(v.type, callees);  // UH-5: the destructors its values run
            for (int c : callees)
                if (!from.count(c)) {
                    from[c] = from[f];
                    work.push_back(c);
                }
        }
    }
    void RaceName(const Expr& e, const FuncInfo& f, const SpawnAt& s, bool written) {
        const GlobalInfo& g = P.globals[static_cast<std::size_t>(e.global)];
        if (g.decl->isThreadLocal) return;
        // A constant array (design note 82) is only read after the program starts, so threads may share it: there is
        // nothing to race with. (A write to one is refused on its own.)
        if (g.decl->constArray) return;
        const std::string spawnFn = P.funcs[static_cast<std::size_t>(s.callee)].display;
        const std::string starter = s.what.empty() ? "the thread `spawn " + spawnFn + "` starts"
                                    : s.what == "async" ? "okay.async's worker threads, as the task of `" + spawnFn + "`"
                                    : s.what[0] == '`' ? "the thread " + s.what + " starts" : "the threads " + s.what + " starts";
        const std::string where = "`" + f.display + "` runs on " + starter + " (" +
                                  P.files[static_cast<std::size_t>(s.file)]->path + ":" + std::to_string(s.line) + ")";
        if (SyncGlobal(g.type)) {
            if (!written) return;
            Fail("OS2084", e.line, e.col,
                 "`" + g.name + "` is shared by every thread; " + where + " and sets it whole, which races with the "
                 "other threads' use: change it only through its methods");
        }
        Fail("OS2084", e.line, e.col,
             "`" + g.name + "` is a module variable that every thread shares, and " + where + " and uses it without "
             "synchronization (a data race): make it `threadlocal`, an Atomic or a Mutex, or give the thread its own value");
    }
    // UH-5 (design note 30.6): the destructors (Cleanup) that ending a value of type t may run: its own, and those of
    // what it holds (fields, items, a List's or Box's type arguments, every type that implements an interface).
    void DropCallees(const Type* t, std::vector<int>& out) {
        std::set<const Type*> seen;
        DropCallees(t, out, seen);
    }
    void DropCallees(const Type* t, std::vector<int>& out, std::set<const Type*>& seen) {
        if (!t || !seen.insert(t).second) return;
        switch (t->kind) {
        case Type::Kind::Array:
        case Type::Kind::Weak: DropCallees(t->elem, out, seen); return;
        case Type::Kind::Iface:
            if (t->ifaceId < 0) return;
            for (const StructInfo& si : P.structs)
                if (!si.isGeneric && si.type &&
                    std::find(si.implements.begin(), si.implements.end(), t->ifaceId) != si.implements.end())
                    DropCallees(si.type, out, seen);
            return;
        case Type::Kind::Enum:
            if (t->enumId < 0) return;
            for (const VariantInfo& v : P.enums[static_cast<std::size_t>(t->enumId)].variants)
                for (const FieldInfo& fi : v.fields) DropCallees(fi.type, out, seen);
            for (const Type* a : P.enums[static_cast<std::size_t>(t->enumId)].targs) DropCallees(a, out, seen);
            return;
        case Type::Kind::Struct: {
            if (t->structId < 0) return;
            const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
            auto c = si.methods.find("Cleanup");
            if (c != si.methods.end()) out.push_back(c->second);
            for (const FieldInfo& fi : si.fields) DropCallees(fi.type, out, seen);
            for (const Type* a : si.targs) DropCallees(a, out, seen);
            return;
        }
        default: return;
        }
    }
    void RaceExpr(const Expr& e, const FuncInfo& f, int unsafe, const SpawnAt& s, std::vector<int>& callees, bool written) {
        if (e.kind == ExprKind::Name && e.global >= 0 && unsafe == 0) RaceName(e, f, s, written);
        if (e.callee >= 0) callees.push_back(e.callee);
        if (e.builtin == kIfaceCall && e.made && e.made->ifaceId >= 0 && e.variant >= 0) {
            // UH-4: a call through an interface value may run the method of any type that implements it
            const IfaceInfo& ii = P.ifaces[static_cast<std::size_t>(e.made->ifaceId)];
            if (static_cast<std::size_t>(e.variant) < ii.methods.size()) {
                const std::string& name = ii.methods[static_cast<std::size_t>(e.variant)].name;
                for (const StructInfo& si : P.structs) {
                    if (si.isGeneric || std::find(si.implements.begin(), si.implements.end(), e.made->ifaceId) == si.implements.end())
                        continue;
                    auto m = si.methods.find(name);
                    if (m != si.methods.end()) callees.push_back(m->second);
                }
            }
        }
        if (e.ty && IsTemporary(e)) DropCallees(e.ty, callees);  // UH-5: a temporary ends with its statement
        // the place being set is the root of a field or element path: `g.x = 1` and `g[2] = 1` set g
        const bool path = e.kind == ExprKind::Field || e.kind == ExprKind::Index;
        for (std::size_t i = 0; i < e.kids.size(); ++i)
            if (e.kids[i]) RaceExpr(*e.kids[i], f, unsafe, s, callees, written && path && i == 0);
        if (e.orElse) RaceExpr(*e.orElse, f, unsafe, s, callees, false);  // `F(..) catch value` (design note 35)
        if (e.stmt) RaceWalk(*e.stmt, f, unsafe, s, callees);  // round E1: a `match` value's guards, `throw` as a value
    }
    void RaceWalk(const Stmt& st, const FuncInfo& f, int unsafe, const SpawnAt& s, std::vector<int>& callees) {
        int u = unsafe + (st.kind == StmtKind::Unsafe ? 1 : 0);
        if (st.expr) RaceExpr(*st.expr, f, u, s, callees, false);
        if (st.target) RaceExpr(*st.target, f, u, s, callees, true);
        for (const auto& b : st.body)
            if (b) RaceWalk(*b, f, u, s, callees);
        for (const Stmt* k : {st.thenS.get(), st.elseS.get(), st.loop.get(), st.init.get(), st.step.get()})
            if (k) RaceWalk(*k, f, u, s, callees);
        for (const auto& cv : st.caseValues)
            for (const auto& c : cv)
                if (c) RaceExpr(*c, f, u, s, callees, false);
        for (const MatchArm& a : st.arms) {
            if (a.guard) RaceExpr(*a.guard, f, u, s, callees, false);
            if (a.body) RaceWalk(*a.body, f, u, s, callees);
        }
    }

    // Calls the compiler answers itself (design note section 22): SizeOf<T>(), NeedsCleanup<T>().
    const Type* Intrinsic(Expr& e, Expr& callee) {
        const std::string name = callee.text;
        std::size_t nargs = e.kids.size() - 1;
        auto args = [&](std::size_t n) {
            if (nargs != n)
                Fail("OS2005", callee.line, callee.col, "`" + name + "` takes " + Plural(n, "argument") + ", got " + std::to_string(nargs));
            if (!callee.typeArgs.empty()) Fail("OS2056", callee.line, callee.col, "`" + name + "` takes no type arguments");
        };
        // `x.Name(rest)`: the call turned into a method call on its first argument
        auto toMethod = [&](const char* method) {
            auto f = std::make_unique<Expr>();
            f->kind = ExprKind::Field;
            f->text = method;
            f->line = callee.line;
            f->col = callee.col;
            f->kids.push_back(std::move(e.kids[1]));
            e.kids.erase(e.kids.begin() + 1);
            e.kids[0] = std::move(f);
            return Call(e);
        };
        if (name == "CleanupAt") {
            // CleanupAt(p): run the cleanup of the value p points at (unsafe: p must point at one, and it must not be
            // used afterwards); what okay.mem's Box and the collections do with what they hold
            args(1);
            NeedUnsafe(callee.line, callee.col, "`CleanupAt`");
            const Type* pt = Check(*e.kids[1], nullptr);
            if (pt->kind != Type::Kind::Ptr) FailAt("OS2002", *e.kids[1], "`CleanupAt` takes a pointer, found " + pt->name);
            e.builtin = kCleanupAt;
            e.made = pt->elem;
            return voidT;
        }
        if (name == "CleanupAndFree") {
            // CleanupAndFree(p, size): CleanupAt(p), then okay.mem's Free of the block (unsafe, as CleanupAt). Inside a
            // struct's Cleanup (okay.mem's Box), a value of that same struct met in the cleanup is not cleaned up by a
            // nested call: its block waits on a work list, so a long chain of Boxes needs no stack per link (38.7)
            args(2);
            NeedUnsafe(callee.line, callee.col, "`CleanupAndFree`");
            const Type* pt = Check(*e.kids[1], nullptr);
            if (pt->kind != Type::Kind::Ptr) FailAt("OS2002", *e.kids[1], "`CleanupAndFree` takes a pointer, found " + pt->name);
            Require(*e.kids[2], Check(*e.kids[2], u64), u64);
            const ModScope& mem = ScopeOf("okay.mem");
            P.memAlloc = mem.funcs.at("Alloc");
            P.memFree = mem.funcs.at("Free");
            e.builtin = kCleanupAndFree;
            e.made = pt->elem;
            return voidT;
        }
        if (name == "panic") {
            args(1);
            // The message: a literal (kept in the program's data with its place), or since design note 211 any text
            // (a string_view, a string, `$".."`), written out when the panic happens.
            Require(*e.kids[1], Check(*e.kids[1], strT), strT);
            e.builtin = kPanic;
            return voidT;
        }
        if (name == "CheckIndex") {
            // CheckIndex(i, n): the program panics with "index out of bounds" unless i < n (the collections' check)
            args(2);
            for (int k = 1; k <= 2; ++k) Require(*e.kids[static_cast<std::size_t>(k)], Check(*e.kids[static_cast<std::size_t>(k)], u64), u64);
            e.builtin = kCheckIndex;
            return voidT;
        }
        if (name == "Hash" || name == "Equal") {
            // Hash(x): an unsigned long from a whole number, bool, char, plain enum or str (okay.hash's HashU64 and HashStr),
            // or x.Hash() for a struct. Equal(a, b): a == b, or a.Equals(b) for a struct. What Map's keys need.
            args(name == "Hash" ? 1 : 2);
            const Type* t = Check(*e.kids[1], nullptr);
            if (t->kind == Type::Kind::Struct) return toMethod(name == "Hash" ? "Hash" : "Equals");
            if (name == "Hash" && (t->IsFloat() || IsArrayValue(t) || (t->kind == Type::Kind::Enum && t->payload))) {
                e.kids[1]->prechecked = true;  // round E3: x.Hash() of every value (ValueMethod)
                return toMethod("Hash");
            }
            if (!t->IsInt() && t != boolT && !t->IsChar() && !t->IsPlainEnum() && t != strT)
                FailAt("OS2002", *e.kids[1], "`" + name + "` takes a whole number, a bool, a char, a plain enum, a string_view, or a "
                                             "struct with a " + (name == "Hash" ? "Hash()" : "Equals(other)") + " method; found " + t->name);
            if (name == "Equal") {
                e.kind = ExprKind::Binary;
                e.op = "==";
                e.kids.erase(e.kids.begin());
                return CheckInner(e, nullptr);
            }
            int f = FindNamed(t == strT ? "HashStr" : "HashU64", ScopeOf("okay.hash"), kFindFunc, callee.line, callee.col);
            if (f < 0) Fail("OS2001", callee.line, callee.col, "okay.hash has no HashU64/HashStr");
            e.builtin = kHash;
            e.callee = f;
            return u64;
        }
        if (name == "LambdaEnvSize" && mod && mod->name == "okay.thread") {
            // design note 71: the bytes of the captures block of the lambda whose own type F is (0 for none, a named
            // function, or a plain function type): okay.thread copies it for a task that outlives the frame it was made in
            if (callee.typeArgs.size() != 1 || nargs != 0)
                Fail("OS2056", callee.line, callee.col, "`LambdaEnvSize` takes one type argument and no arguments");
            const Type* t = Resolve(*callee.typeArgs[0], *mod);
            e.made = t;
            e.isConst = true;
            e.builtin = kSizeOf;
            e.value = t->kind == Type::Kind::Func && t->lambdaFn >= 0 && t->fnEnv
                          ? P.funcs[static_cast<std::size_t>(t->lambdaFn)].envSize : 0;
            return u64;
        }
        if (name == "SizeOf" || name == "NeedsCleanup" || name == "AlignOf") {
            if (callee.typeArgs.size() != 1)
                Fail("OS2056", callee.line, callee.col, "`" + name + "` takes one type argument: " + name + "<T>()");
            if (nargs != 0) Fail("OS2005", callee.line, callee.col, "`" + name + "<T>()` takes no arguments");
            const Type* t = Resolve(*callee.typeArgs[0], *mod);
            e.made = t;
            e.isConst = true;
            if (t->kind == Type::Kind::Struct) Layout(t->structId);
            if (t->kind == Type::Kind::Enum) LayoutEnum(t->enumId);
            if (name == "SizeOf" || name == "AlignOf") {  // AlignOf: design note 150
                e.builtin = kSizeOf;
                e.value = name == "SizeOf" ? t->size : t->align;
                return u64;
            }
            e.builtin = kNeedsCleanup;
            e.value = NeedsCleanup(t) ? 1 : 0;
            return boolT;
        }
        return nullptr;
    }
    // Design note 3.1 rule 1: a value needs cleanup when its type has a Cleanup method, or holds a value that does.
    bool HoldsLock(const Type* t) {
        NeedsCleanup(t);  // lays the type out
        return TypeHoldsLock(P, t);
    }
    bool NeedsCleanup(const Type* t) {
        if (t->cleanup >= 0) return t->cleanup == 1;
        if (t->kind == Type::Kind::Struct) Layout(t->structId);
        if (t->kind == Type::Kind::Enum) LayoutEnum(t->enumId);
        if (t->kind == Type::Kind::Array) NeedsCleanup(t->elem);
        return TypeNeedsCleanup(P, t);
    }

    // Design note 3.1 rule 5: while a value is lent to be changed (`ref`), nothing else in the same call may use it.
    static void Roots(const Expr& e, std::vector<int>& out) {
        if (e.kind == ExprKind::Name && e.var >= 0) out.push_back(e.var);
        for (const auto& k : e.kids)
            if (k) Roots(*k, out);
    }
    static int RootVar(const Expr* e) {
        while (e && (e->kind == ExprKind::Field || (e->kind == ExprKind::Index && e->kids[0]->ty &&
                                                    e->kids[0]->ty->kind == Type::Kind::Array)))
            e = e->kids[0].get();
        return e && e->kind == ExprKind::Name ? e->var : -1;
    }
    // Design note 98: a place as its root variable and the steps from it. A step is ".f" (a field), "[k]" (an array item
    // at a constant index), "" (an array item at an index not known while compiling) or "@k" / "@" (an item of a List
    // at a constant index / at the index expression idx, null when it is not known here). A List's At and Get never move
    // its items, so two items of one List are apart unless their indexes are equal; any other call with a `ref` result
    // names some place inside its receiver (and a `ref this` one may change all of it): its steps end at the receiver.
    struct Step {
        std::string s;
        const Expr* idx = nullptr;
    };
    struct Loc {
        int root = -1;            // -1: not known
        std::vector<Step> steps;
        const Expr* item = nullptr;  // the List item the place is in, reached through fields of structs only
        long long itemOff = 0;       // the place's offset in that item
    };
    // A List's At or Get (okay.collections): the calls that name an item without moving the others.
    bool ListItemCall(const Expr& e) const {
        if (e.kind != ExprKind::Call || !e.refPlace || e.callee < 0 || e.builtin != kNoBuiltin || e.thisMode < 0 ||
            e.kids.size() != 2 || e.kids[0]->kind != ExprKind::Field || e.kids[0]->kids.empty())
            return false;
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(e.callee)];
        if (g.methodOf < 0 || (g.name != "At" && g.name != "Get")) return false;
        const StructInfo* si = &P.structs[static_cast<std::size_t>(g.methodOf)];
        if (si->templ >= 0) si = &P.structs[static_cast<std::size_t>(si->templ)];
        return si->name == "List" && si->module == "okay.collections";
    }
    // throughRefs: a `ref` local stands for the place it names (its variable and lentPath).
    Loc LocOf(const Expr* e, bool throughRefs) const {
        Loc out;
        std::vector<Step> rev;
        bool fieldsOnly = true;  // only fields of structs so far: the item's address is the place's minus itemOff
        long long off = 0;
        while (e) {
            if (e->kind == ExprKind::Field && !e->isLength && e->variant < 0 && e->caseField < 0 && !e->kids.empty() &&
                e->kids[0]) {
                if (e->kids[0]->ty && e->kids[0]->ty->isClass) fieldsOnly = false;
                if (fieldsOnly) off += e->fieldOffset;
                rev.push_back({"." + e->text, nullptr});
                e = e->kids[0].get();
            } else if (e->kind == ExprKind::Index && e->kids[0]->ty && e->kids[0]->ty->kind == Type::Kind::Array) {
                rev.push_back({e->kids[1]->isConst ? "[" + Dec(e->kids[1]->value) + "]" : "", nullptr});
                fieldsOnly = false;
                e = e->kids[0].get();
            } else if (e->kind == ExprKind::Call && e->refPlace && e->thisMode >= 0 && e->kids[0]->kind == ExprKind::Field &&
                       !e->kids[0]->kids.empty()) {
                if (ListItemCall(*e)) {
                    if (fieldsOnly && !out.item) {
                        out.item = e;
                        out.itemOff = off;
                    }
                    const Expr* i = e->kids[1].get();
                    rev.push_back({i->isConst ? "@" + Dec(i->value) : "@", i});
                } else {
                    rev.clear();
                }
                fieldsOnly = false;
                e = e->kids[0]->kids[0].get();
            } else {
                break;
            }
        }
        if (!e || e->kind != ExprKind::Name || e->var < 0 || e->global >= 0) return Loc{};
        out.root = e->var;
        const VarInfo& vi = fn->vars[static_cast<std::size_t>(e->var)];
        if (throughRefs && vi.refLocal && vi.lentFrom >= 0 && vi.lentPathKnown) {
            out.root = vi.lentFrom;
            for (const std::string& p : vi.lentPath) out.steps.push_back({p, nullptr});
        }
        out.steps.insert(out.steps.end(), rev.rbegin(), rev.rend());
        return out;
    }
    // Two index expressions that give the same value in one call: the same constant, or the same variables, fields,
    // casts and operators (no call, which could change something).
    static bool SameValue(const Expr& a, const Expr& b) {
        if (a.isConst || b.isConst) return a.isConst && b.isConst && a.value == b.value;
        if (a.kind != b.kind || a.ty != b.ty || a.kids.size() != b.kids.size()) return false;
        switch (a.kind) {
        case ExprKind::Name: return a.var >= 0 ? a.var == b.var : (a.global >= 0 && a.global == b.global);
        case ExprKind::Field:
            if (a.text != b.text || a.isLength != b.isLength) break;
            return a.kids.size() == 1 && SameValue(*a.kids[0], *b.kids[0]);
        case ExprKind::Cast:
        case ExprKind::Unary:
        case ExprKind::Binary:
        case ExprKind::Index:
            if (a.op != b.op) return false;
            for (std::size_t i = 0; i < a.kids.size(); ++i)
                if (!a.kids[i] || !b.kids[i] || !SameValue(*a.kids[i], *b.kids[i])) return false;
            return !(a.kind == ExprKind::Unary && a.op == "*");
        default: break;
        }
        return false;
    }
    enum class Rel { Apart, Maybe, Same };
    // Whether two places of one variable overlap: Apart (different fields, items at different constant indexes),
    // Maybe (only an item of a List whose indexes are not known to differ), or Same (they overlap, or may in a way no
    // check finds while the program runs).
    static Rel Compare(const Loc& a, const Loc& b) {
        if (a.root != b.root) return Rel::Apart;
        bool maybe = false;
        for (std::size_t i = 0; i < a.steps.size() && i < b.steps.size(); ++i) {
            const Step& x = a.steps[i];
            const Step& y = b.steps[i];
            const bool ix = !x.s.empty() && x.s[0] == '@', iy = !y.s.empty() && y.s[0] == '@';
            if (ix && iy) {
                if (x.s.size() > 1 && y.s.size() > 1) {
                    if (x.s != y.s) return Rel::Apart;
                } else if (!(x.idx && y.idx && SameValue(*x.idx, *y.idx))) {
                    maybe = true;
                }
                continue;
            }
            if (x.s.empty() || y.s.empty()) continue;  // an array item at an index not known while compiling
            if (x.s != y.s) return Rel::Apart;
        }
        return maybe ? Rel::Maybe : Rel::Same;
    }
    // Design note 38: a variable lent to be changed (`ref a`, or a lambda that borrows it) could be given another object
    // while the call runs, and the old object could end with it: so nothing else in the same call may reach through
    // that variable into a class object (the lowering does not keep a count for such places).
    static int OwnRoot(const Expr* e) {  // the variable whose own storage the place is in (not through an object), or -1
        while (e->kind == ExprKind::Field || (e->kind == ExprKind::Index && e->kids[0]->ty &&
                                              e->kids[0]->ty->kind == Type::Kind::Array)) {
            if (e->kind == ExprKind::Field && e->kids[0]->ty && e->kids[0]->ty->isClass) return -1;
            e = e->kids[0].get();
        }
        return e->kind == ExprKind::Name ? e->var : -1;
    }
    static int ClassRoot(const Expr* e) {  // the variable a place reaches a class object through, or -1
        bool crossed = e->ty && e->ty->isClass;
        for (;;) {
            if (e->kind == ExprKind::Field && e->variant < 0 && !e->isLength && !e->kids.empty()) {
                if (e->kids[0]->ty && e->kids[0]->ty->isClass) crossed = true;
                e = e->kids[0].get();
            } else if (e->kind == ExprKind::Index && e->kids[0]->ty && e->kids[0]->ty->kind == Type::Kind::Array) {
                e = e->kids[0].get();
            } else if (e->kind == ExprKind::Call && e->refPlace && e->kids[0]->kind == ExprKind::Field && e->thisMode >= 0) {
                e = e->kids[0]->kids[0].get();
            } else {
                break;
            }
        }
        return crossed && e->kind == ExprKind::Name ? e->var : -1;
    }
    static void RefRoots(const Expr& e, std::set<int>& out) {
        if (e.refArg) {
            int r = OwnRoot(&e);
            if (r >= 0) out.insert(r);
        }
        if (e.kind == ExprKind::Lambda && e.borrowing)
            for (const auto& k : e.kids)
                if (k && k->var >= 0) out.insert(k->var);
        for (const auto& k : e.kids)
            if (k) RefRoots(*k, out);
        if (e.orElse) RefRoots(*e.orElse, out);
        if (e.stmt && e.stmt->expr) RefRoots(*e.stmt->expr, out);
    }
    void ClassLendCheck(const Expr& place, const Expr& other) {
        int r = ClassRoot(&place);
        if (r < 0) return;
        std::set<int> roots;
        RefRoots(other, roots);
        if (roots.count(r))
            FailAt("OS2049", place, "`" + fn->vars[static_cast<std::size_t>(r)].name + "` is lent to be changed in this " +
                                        "statement, so the object it refers to cannot be used in it (it could be replaced "
                                        "and end while it is used)");
    }
    void ExclusiveCheck(Expr& call, const Expr* refThis, bool runtimeOk = true) {
        if (fn) {
            std::vector<const Expr*> places;
            if (call.kids[0]->kind == ExprKind::Field && call.thisMode >= 0) places.push_back(call.kids[0]->kids[0].get());
            for (std::size_t i = 1; i < call.kids.size(); ++i) places.push_back(call.kids[i].get());
            for (const Expr* p : places)
                for (const Expr* o : places)
                    if (o != p) ClassLendCheck(*p, *o);
        }
        // Design note 98: the places lent to be changed, as variables and steps. Two of one variable conflict unless
        // they are apart (different fields, items at different constant indexes); when they are only maybe the same
        // item of a List, the call checks that while the program runs (a panic when they are).
        struct Lent {
            std::size_t kid;
            const Expr* e;
            Loc loc;
            int direct;  // the variable the expression starts from (a `ref` local itself)
        };
        std::vector<Lent> lent;
        if (refThis) lent.push_back({0, refThis, LocOf(refThis, true), RootVar(refThis)});
        for (std::size_t i = 1; i < call.kids.size(); ++i)
            if (call.kids[i]->refArg) lent.push_back({i, call.kids[i].get(), LocOf(call.kids[i].get(), true), RootVar(call.kids[i].get())});
        for (const Lent& l : lent) {
            if (l.loc.root < 0) continue;
            std::vector<std::pair<std::size_t, const Expr*>> others;
            if (refThis && l.e != refThis) others.push_back({0, refThis});
            if (call.kids[0]->kind == ExprKind::Field && !refThis && call.thisMode >= 0) others.push_back({0, call.kids[0]->kids[0].get()});
            for (std::size_t i = 1; i < call.kids.size(); ++i)
                if (call.kids[i].get() != l.e) others.push_back({i, call.kids[i].get()});
            const std::string& name = fn->vars[static_cast<std::size_t>(l.loc.root)].name;
            for (const auto& ko : others) {
                const Expr* o = ko.second;
                const bool lentToo = o->refArg || o == refThis;
                // a number, bool, char or pointer is read into a register before the call starts: a copy, so reading the
                // lent value for it is safe (`list.Push(list.Length())`); an aggregate is passed by its address, but a
                // new one built in the call's arguments is its own (`s.items.Push(Item { n = s.count })`)
                // ... but a call inside it runs first: one that lends the lent place's variable to be changed could move
                // the place (a List item) before the call uses it (design note 101: `xs.At(0).items.Push(Grow(ref xs))`)
                if (!lentToo && o->ty && (!o->ty->IsAggregate() || BuiltCopy(*o))) {
                    const Loc moving = MovingPart(l.loc);
                    if ((ReachedThroughCall(l.e) || moving.steps.size() < l.loc.steps.size()) && LendsVar(*o, moving))
                        FailAt("OS2049", *o, "`" + name + "` is lent to be changed in this call, so it cannot be changed " +
                                                 "while the call's arguments are worked out (the place lent could move)");
                    continue;
                }
                const Loc lo = LocOf(o, true);
                if (lo.root == l.loc.root) {
                    const Rel r = Compare(l.loc, lo);
                    if (r == Rel::Apart) continue;
                    if (r == Rel::Maybe && SameItemCheckable(call, runtimeOk, l.kid, l.loc, ko.first, lo)) {
                        AddSameItem(call, l.kid, l.loc, ko.first, lo);
                        continue;
                    }
                    if (lentToo)
                        FailAt("OS2049", *o, "`" + name + "` is lent to be changed twice in this call" +
                                                 (r == Rel::Maybe ? std::string(" (these may be the same item; a check while "
                                                                                "the program runs is only made for two "
                                                                                "items of a List given as `ref xs.At(i)`, "
                                                                                "`ref xs[i]` or a field of one)")
                                                                  : std::string()));
                    FailAt("OS2049", *o, "`" + name + "` is lent to be changed in this call, so it cannot be used again in it");
                }
                if (lentToo) continue;  // two places of different variables (or one not known here)
                // design note 112: a value made only from fields of the variable apart from the lent one (`s.dec.Open(
                // s.bytes.Items())`) cannot be changed through the lent place, nor change it
                const bool apart = l.direct == l.loc.root && OwnRoot(l.e) == l.loc.root && UsesOnlyApart(*o, l.loc);
                std::vector<int> used;
                Roots(*o, used);
                for (int u : used) {
                    const VarInfo& uv = fn->vars[static_cast<std::size_t>(u)];
                    if (apart && u == l.loc.root) continue;
                    if (u == l.loc.root || u == l.direct || (uv.refLocal && uv.lentFrom == l.loc.root))
                        FailAt("OS2049", *o, "`" + fn->vars[static_cast<std::size_t>(u)].name +
                                                 "` is lent to be changed in this call, so it cannot be used again in it");
                }
            }
        }
    }
    // Design note 112: a view argument that looks only into fields of c apart from `lent`, the place of c lent with
    // `ref` in the same call (`s.dec.Open(s.bytes.Items())`): the call cannot move its bytes. The view must name c
    // itself; one taken earlier into a local (`var v = s.bytes.Items()`) only knows it looks into c (OS2155 stays).
    bool ViewApart(const Expr& view, const Expr& lent, int c) const {
        if (OwnRoot(&lent) != c || RootVar(&lent) != c) return false;
        const Loc at = LocOf(&lent, true);
        if (at.root != c) return false;
        std::vector<int> used;
        Roots(view, used);
        for (int u : used) {
            if (u == c) continue;
            const std::vector<int>& vr = fn->vars[static_cast<std::size_t>(u)].viewRoots;
            if (std::find(vr.begin(), vr.end(), c) != vr.end()) return false;
            if (fn->vars[static_cast<std::size_t>(u)].refLocal && fn->vars[static_cast<std::size_t>(u)].lentFrom == c) return false;
        }
        return UsesOnlyApart(view, at);
    }
    // Design note 112: whether every use of lent.root inside e is a place in that variable's own storage (fields and
    // array items, no class object crossed) apart from `lent` (Compare): a method's receiver counts as the place it
    // is called on (`s.bytes.Items()` reads s.bytes); a lambda, a `match` value or anything else that names the
    // variable in another way answers no.
    bool UsesOnlyApart(const Expr& e, const Loc& lent) const {
        const int root = lent.root;
        bool ok = true;
        std::function<void(const Expr&, const Expr*)> walk = [&](const Expr& x, const Expr* top) {
            if (!ok) return;
            switch (x.kind) {
            case ExprKind::Name:
                if (x.var == root) {
                    const Expr* place = top ? top : &x;
                    if (OwnRoot(place) != root || Compare(lent, LocOf(place, true)) != Rel::Apart) ok = false;
                }
                return;
            case ExprKind::Field:
                if (x.variant < 0 && x.caseField < 0 && !x.isLength && x.kids.size() == 1 && x.kids[0]) {
                    walk(*x.kids[0], top ? top : &x);
                    return;
                }
                break;
            case ExprKind::Index:
                if (x.kids.size() == 2 && x.kids[0] && x.kids[1] && x.kids[0]->ty && x.kids[0]->ty->kind == Type::Kind::Array) {
                    walk(*x.kids[0], top ? top : &x);
                    walk(*x.kids[1], nullptr);
                    return;
                }
                break;
            case ExprKind::Call:
                if (!x.kids.empty() && x.kids[0] && x.kids[0]->kind == ExprKind::Field && x.thisMode >= 0 &&
                    x.kids[0]->kids.size() == 1 && x.kids[0]->kids[0]) {
                    walk(*x.kids[0]->kids[0], nullptr);  // the receiver, as its own place
                    for (std::size_t i = 1; i < x.kids.size(); ++i)
                        if (x.kids[i]) walk(*x.kids[i], nullptr);
                    if (x.orElse) walk(*x.orElse, nullptr);
                    return;
                }
                break;
            case ExprKind::Lambda:
            case ExprKind::MatchExpr: {
                std::vector<int> used;
                Roots(x, used);
                for (int u : used)
                    if (u == root) ok = false;
                if (x.stmt) ok = false;
                return;
            }
            default:
                break;
            }
            if (x.stmt) {  // code that runs statements of its own (a `match` value's arms): not looked into here
                ok = false;
                return;
            }
            for (const auto& k : x.kids)
                if (k) walk(*k, nullptr);
            if (x.orElse) walk(*x.orElse, nullptr);
        };
        walk(e, nullptr);
        return ok;
    }
    // Design note 101: a place reached through a call with a `ref` result (a List's At, a Map's At): its storage can
    // move when its variable changes. A place of fields and array items only is in the variable itself, which stays.
    static bool ReachedThroughCall(const Expr* e) {
        if (!e) return false;
        if (e->kind == ExprKind::Call) return e->refPlace && e->thisMode >= 0 && e->kids[0]->kind == ExprKind::Field;
        const bool inside = (e->kind == ExprKind::Field && !e->kids.empty()) ||
                            (e->kind == ExprKind::Index && e->kids[0]->ty && e->kids[0]->ty->kind == Type::Kind::Array);
        return inside && ReachedThroughCall(e->kids[0].get());
    }
    // The part of a lent place whose change can move it: the List it is an item of (its steps before the last List
    // item step), or, through another call with a `ref` result (a Map's At, which LocOf counts as its whole receiver),
    // that receiver.
    static Loc MovingPart(const Loc& l) {
        Loc out;
        out.root = l.root;
        std::size_t n = l.steps.size();
        for (std::size_t i = l.steps.size(); i-- > 0;)
            if (!l.steps[i].s.empty() && l.steps[i].s[0] == '@') {
                n = i;
                break;
            }
        out.steps.assign(l.steps.begin(), l.steps.begin() + static_cast<std::ptrdiff_t>(n));
        return out;
    }
    // Whether `e` lends a place to be changed that holds `moving` (it, or a place it is inside, or may be: an item of
    // the same List at an index not known to differ): a `ref` argument, a `ref this` receiver or a lambda that borrows
    // its variable, anywhere inside. A change inside an item of that List, or to a field apart from it, moves nothing.
    bool LendsVar(const Expr& e, const Loc& moving) const {
        auto hits = [&](const Expr* p) {
            const Loc lp = LocOf(p, true);
            return lp.root == moving.root && lp.steps.size() <= moving.steps.size() && Compare(moving, lp) != Rel::Apart;
        };
        if (e.refArg && hits(&e)) return true;
        if (e.kind == ExprKind::Call && e.thisMode == static_cast<int>(ParamMode::Ref) && e.kids[0]->kind == ExprKind::Field &&
            !e.kids[0]->kids.empty() && e.kids[0]->kids[0] && hits(e.kids[0]->kids[0].get()))
            return true;
        if (e.kind == ExprKind::Lambda && e.borrowing)
            for (const auto& k : e.kids)
                if (k && k->var >= 0 && k->var == moving.root) return true;
        for (const auto& k : e.kids)
            if (k && LendsVar(*k, moving)) return true;
        if (e.orElse && LendsVar(*e.orElse, moving)) return true;
        if (e.stmt && e.stmt->expr && LendsVar(*e.stmt->expr, moving)) return true;
        return false;
    }
    // A struct, array or tuple literal is a new value, built in its own place before the call starts, and what it reads
    // is copied into it then (design note 98.7). Only literals that read and change nothing are counted: their parts are
    // numbers, names, fields, items (of arrays, or of a List through At, Get or [ ], which move nothing), casts,
    // operators and such literals, with no other call (a call could change the lent variable before the call that
    // borrows it starts: `xs.At(0).items.Push(Item { n = Grow(ref xs) })`).
    bool BuiltCopy(const Expr& e) const {
        if (e.kind != ExprKind::StructLit && e.kind != ExprKind::ArrayLit && e.kind != ExprKind::Tuple) return false;
        return ReadsOnly(e);
    }
    bool ReadsOnly(const Expr& e) const {
        switch (e.kind) {
        case ExprKind::Int: case ExprKind::Float: case ExprKind::Char: case ExprKind::Bool: case ExprKind::Str:
        case ExprKind::Name: case ExprKind::Unary: case ExprKind::Binary: case ExprKind::Field: case ExprKind::Index:
        case ExprKind::Cast: case ExprKind::StructLit: case ExprKind::ArrayLit: case ExprKind::Tuple:
            break;
        case ExprKind::Call:
            if (ListItemCall(e)) break;
            return false;
        default:
            return false;
        }
        if (e.stmt || e.orElse) return false;
        for (const auto& k : e.kids)
            if (k && !ReadsOnly(*k)) return false;
        return true;
    }
    // Design note 98: two places that may be the same List item can be checked while the program runs when both are
    // that item or fields of it (struct fields only, so the item's address is the place's minus a constant), the item
    // has a size, and the call is one of the program's own (the lowering compares the two addresses before it).
    bool SameItemCheckable(const Expr& call, bool runtimeOk, std::size_t ka, const Loc& a, std::size_t kb, const Loc& b) const {
        if (!runtimeOk || !a.item || !b.item || !a.item->ty || !b.item->ty) return false;
        // an item of size 0 (two are never in conflict, and every index gives one address); a type parameter's size
        // is known in each instance, which is checked again
        auto sized = [](const Type* t) { return t->kind == Type::Kind::Param || t->size > 0; };
        if (!sized(a.item->ty) || !sized(b.item->ty)) return false;
        // a class method's receiver is passed as the reference, not its place
        const Expr* recv = call.kids[0]->kind == ExprKind::Field && call.thisMode >= 0 ? call.kids[0]->kids[0].get() : nullptr;
        if ((ka == 0 || kb == 0) && (!recv || !recv->ty || recv->ty->isClass || call.thisMode == static_cast<int>(ParamMode::Own)))
            return false;
        return true;
    }
    static void AddSameItem(Expr& call, std::size_t ka, const Loc& a, std::size_t kb, const Loc& b) {
        const int x = static_cast<int>(ka < kb ? ka : kb), y = static_cast<int>(ka < kb ? kb : ka);
        const long long delta = ka < kb ? a.itemOff - b.itemOff : b.itemOff - a.itemOff;
        for (const SameItemCheck& c : call.sameItem)
            if (c.a == x && c.b == y) return;
        call.sameItem.push_back(SameItemCheck{x, y, delta});
    }

    // okay.math's intrinsics (section 21), or null when `member` is not one. The compiler lowers them itself (the
    // square root is one SSE instruction; Floor and the wrapping operations are a few IR operations).
    const Type* MathIntrinsic(Expr& e, const std::string& member, const Expr& callee) {
        std::size_t nargs = e.kids.size() - 1;
        const std::string full = "math." + member;
        if (member == "Sqrt" || member == "Floor") {
            if (nargs != 1) Fail("OS2005", callee.line, callee.col, "`" + full + "` takes 1 argument, got " + std::to_string(nargs));
            const Type* t = Check(*e.kids[1], nullptr);
            if (t->kind == Type::Kind::Param) {  // a body checked against its constraints: math.Floating will do
                NeedParam(t, kFloating, "`" + full + "`", callee.line, callee.col);
                return t;
            }
            if (!t->IsFloat()) FailAt("OS2002", *e.kids[1], "`" + full + "` takes float or double, found " + t->name);
            e.builtin = member == "Sqrt" ? kMathSqrt : kMathFloor;
            return t;
        }
        if (member == "Bits" || member == "FromBits") {
            // round E2: one name for both widths, like Sqrt and Floor (the result's type follows the argument's: a
            // double's bits are an unsigned long, a float's an unsigned int); each width is its own function below
            if (nargs != 1) Fail("OS2005", callee.line, callee.col, "`" + full + "` takes 1 argument, got " + std::to_string(nargs));
            Expr& arg = *e.kids[1];
            const Type* t = IsAnyLiteral(arg) ? Check(arg, u64) : Check(arg, nullptr);
            arg.prechecked = true;
            const char* body = nullptr;
            if (member == "Bits") body = t == f64T ? "DoubleBits" : t == f32T ? "FloatBits" : nullptr;
            else body = t == u64 ? "DoubleFromBits" : t == u32 ? "FloatFromBits" : nullptr;
            if (!body)
                FailAt("OS2002", arg, "`" + full + "` takes " +
                                          (member == "Bits" ? std::string("float or double") :
                                                              std::string("unsigned int (a float's bits) or unsigned long (a double's)")) +
                                          ", found " + t->name);
            return CallFunction(e, ScopeOf("okay.math").funcs.at(body), callee, member);
        }
        if (member == "AddOverflows" || member == "SubOverflows" || member == "MulOverflows" || member == "DivOverflows") {
            // design note 116.5: whether the exact result of a op b is no value of their (one) integer type. The
            // code generator reads the CPU's overflow or carry flag for 64-bit operands (Lower.cpp).
            if (nargs != 2) Fail("OS2005", callee.line, callee.col, "`" + full + "` takes 2 arguments, got " + std::to_string(nargs));
            Expr& a = *e.kids[1];
            Expr& b = *e.kids[2];
            const Type* t = IsAnyLiteral(a) && !IsAnyLiteral(b) ? Check(b, nullptr) : Check(a, nullptr);
            if (t->kind == Type::Kind::Param) {
                NeedParam(t, kInteger, "`" + full + "`", callee.line, callee.col);
            } else if (!t->IsInt()) {
                FailAt("OS2002", IsAnyLiteral(a) && !IsAnyLiteral(b) ? b : a,
                       "`" + full + "` takes two whole numbers of one type, found " + t->name);
            }
            if (IsAnyLiteral(a) && !IsAnyLiteral(b)) {
                b.prechecked = true;
                Require(a, Check(a, t), t);
            } else {
                a.prechecked = true;
                Require(b, Check(b, t), t);
            }
            e.builtin = member == "AddOverflows" ? kAddOverflows : member == "SubOverflows" ? kSubOverflows
                        : member == "MulOverflows" ? kMulOverflows : kDivOverflows;
            if (t->IsInt() && a.isConst && b.isConst) {
                e.isConst = true;
                e.value = IntIntrinsicValue(e.builtin, t->size, t->isSigned, a.value, b.value);
            }
            return boolT;
        }
        if (member == "CountOnes" || member == "LeadingZeros" || member == "TrailingZeros" || member == "SwapBytes" ||
            member == "RotateLeft" || member == "RotateRight") {
            // design note 116.7: the bit functions, for every integer type; the counts give an int, the others the
            // operand's type; a rotate's count is any whole number, taken modulo the width
            const bool rotate = member == "RotateLeft" || member == "RotateRight";
            const std::size_t takes = rotate ? 2 : 1;
            if (nargs != takes)
                Fail("OS2005", callee.line, callee.col,
                     "`" + full + "` takes " + Plural(takes, "argument") + ", got " + std::to_string(nargs));
            Expr& x = *e.kids[1];
            const Type* t = Check(x, nullptr);
            const bool count = member == "CountOnes" || member == "LeadingZeros" || member == "TrailingZeros";
            if (t->kind == Type::Kind::Param) NeedParam(t, kInteger, "`" + full + "`", callee.line, callee.col);
            else if (!t->IsInt()) FailAt("OS2002", x, "`" + full + "` takes a whole number, found " + t->name);
            if (rotate) {
                const Type* nt = Check(*e.kids[2], nullptr);
                if (nt->kind == Type::Kind::Param) NeedParam(nt, kInteger, "the count of `" + full + "`", callee.line, callee.col);
                else if (!nt->IsInt()) FailAt("OS2002", *e.kids[2], "the count of `" + full + "` is a whole number, found " + nt->name);
            }
            e.builtin = member == "CountOnes" ? kCountOnes : member == "LeadingZeros" ? kLeadingZeros
                        : member == "TrailingZeros" ? kTrailingZeros : member == "SwapBytes" ? kSwapBytes
                        : member == "RotateLeft" ? kRotateLeft : kRotateRight;
            if (t->IsInt() && x.isConst && (!rotate || e.kids[2]->isConst)) {
                e.isConst = true;
                e.value = IntIntrinsicValue(e.builtin, t->size, t->isSigned, x.value, rotate ? e.kids[2]->value : 0);
            }
            return count ? i32 : t;
        }
        if (member == "MinValue" || member == "MaxValue") {
            // the smallest and the largest value of an integer type, constants (design note 116.5)
            if (callee.typeArgs.size() != 1)
                Fail("OS2056", callee.line, callee.col, "`" + full + "` takes one type argument: " + full + "<T>()");
            if (nargs != 0) Fail("OS2005", callee.line, callee.col, "`" + full + "<T>()` takes no arguments");
            const Type* t = Resolve(*callee.typeArgs[0], *mod);
            if (t->kind == Type::Kind::Param) {
                NeedParam(t, kInteger, "`" + full + "`", callee.line, callee.col);
                return t;
            }
            if (!t->IsInt())
                Fail("OS2002", callee.typeArgs[0]->line, callee.typeArgs[0]->col,
                     "`" + full + "<T>()` is for the whole-number types, found " + t->name);
            const int bits = t->size * 8;
            e.builtin = kIntLimit;
            e.isConst = true;
            if (member == "MinValue") e.value = t->isSigned ? -(static_cast<i128>(1) << (bits - 1)) : 0;
            else e.value = (static_cast<i128>(1) << (t->isSigned ? bits - 1 : bits)) - 1;
            return t;
        }
        if (member == "Narrow") {
            // math.Narrow<To>(x): x as To when To has that value, else None (design note 116.5). The body is
            // okay.math's NarrowFrom<To, From>, with From the argument's type.
            if (callee.typeArgs.size() != 1)
                Fail("OS2056", callee.line, callee.col,
                     "`" + full + "` takes the type to convert to: " + full + "<unsigned char>(x)");
            if (nargs != 1) Fail("OS2005", callee.line, callee.col, "`" + full + "` takes 1 argument, got " + std::to_string(nargs));
            const Type* to = Resolve(*callee.typeArgs[0], *mod);
            if (to->kind != Type::Kind::Param && !to->IsInt())
                Fail("OS2002", callee.typeArgs[0]->line, callee.typeArgs[0]->col,
                     "`" + full + "<To>(x)` converts between whole-number types, and " + to->name + " is not one (a float "
                     "to a whole number is `x as To`, which stops at the type's limits)");
            Expr& arg = *e.kids[1];
            const Type* from = Check(arg, nullptr);
            arg.prechecked = true;
            if (from->kind != Type::Kind::Param && !from->IsInt())
                FailAt("OS2002", arg, "`" + full + "<To>(x)` converts a whole number, found " + from->name);
            Expr& name = const_cast<Expr&>(callee);
            name.typeArgs.push_back(TypeRefOf(from, arg.line, arg.col));
            return CallFunction(e, ScopeOf("okay.math").funcs.at("NarrowFrom"), callee, member);
        }
        OldMathName(member, callee.line, callee.col);
        if (member == "WrappingAdd" || member == "WrappingSub" || member == "WrappingMul") {
            // round E1 (X23, owner default: one spelling): the wrapping operators replace these calls
            const char* opName = member == "WrappingAdd" ? "+%" : member == "WrappingSub" ? "-%" : "*%";
            Fail("OS2109", callee.line, callee.col,
                 "`" + full + "(a, b)` is now the operator `a " + opName + " b` (and `" + opName +
                     "=`); scripts/okayscript_migrate_types.py rewrites the calls");
        }
        return nullptr;
    }

    // okay.math's names before round E2 (design note 66, owner default: one generic name for every number type, the old
    // names refused with a message naming the new one): OS2120. scripts/okayscript_migrate_types.py rewrites them.
    static void OldMathName(const std::string& n, int line, int col) {
        // the same names are in the migration tool (Python), which rewrites what this refuses
        static const char* const funcs[] = {"IsNan", "IsInf", "IsFinite", "Abs", "CopySign", "Min", "Max", "Clamp",  // dup-allow: C++ and Python lists
                                            "Trunc", "Ceil", "Round", "Fmod", "Hypot", "Sin", "Cos", "Tan", "Asin", "Acos",
                                            "Atan", "Atan2", "Exp", "Exp2", "Log", "Log2", "Log10", "Pow", "Bits",
                                            "FromBits"};
        static const char* const consts[] = {"PI", "TAU", "E", "INF", "NAN"};
        for (const char* f : funcs)
            if (n == std::string(f) + "F32")
                Fail("OS2120", line, col, "`math." + n + "` is now `math." + f + "`: one name for float and double (and, "
                                          "where it means something, every number type); "
                                          "scripts/okayscript_migrate_types.py rewrites the calls");
        for (const char* c : consts)
            if (n == std::string(c) + "_F32")
                Fail("OS2120", line, col, "`math." + n + "` is now `math." + c + "`, which takes the type where it is used "
                                          "(float or double, like a literal); scripts/okayscript_migrate_types.py "
                                          "rewrites it");
    }

    // A call of the function with index `idx` in the program: unsafe, argument count and argument types.
    std::string Where(const Expr& e) const {
        int file = fn ? fn->file : mod->file;
        return P.files[static_cast<std::size_t>(file)]->path + ":" + std::to_string(e.line) + ":" + std::to_string(e.col);
    }

    // The type arguments of a call of a generic: written (`Max<long>(..)`), or worked out from the arguments
    // (design note 2.4: `Max(3, 7)` is `Max<int>`; a literal takes its usual type when nothing else decides).
    // `params` are the generic's parameter types as written, `first` the first one the arguments go to; the
    // arguments checked on the way are left in `pre`.
    std::vector<const Type*> TypeArgsOf(Expr& e, const Expr& callee, const std::vector<TypeParam>& tps,
                                        const std::vector<const TypeRef*>& params, std::size_t first,
                                        const ModScope& gms, const std::string& shown, std::vector<const Type*>& pre,
                                        const std::map<std::string, const Type*>* outer = nullptr,
                                        const TypeRef* resultPat = nullptr, const Type* resultWant = nullptr) {
        std::size_t nargs = e.kids.size() - 1;
        pre.assign(nargs, nullptr);
        std::vector<const Type*> targs;
        if (!callee.typeArgs.empty()) {
            if (!ArityFits(tps, callee.typeArgs.size()))
                Fail("OS2056", callee.line, callee.col,
                     "`" + shown + "` takes " + ArityText(tps) + " (" + shown + "<" + ParamList(tps) +
                         ">), got " + std::to_string(callee.typeArgs.size()));
            return TypeArgList(tps, callee.typeArgs, *mod, gms, shown);
        }
        std::map<std::string, const Type*> got;
        for (int pass = 0; pass < 2; ++pass) {
            for (std::size_t i = 0; i < nargs && first + i < params.size(); ++i) {
                Expr& arg = *e.kids[i + 1];
                if (pre[i] || arg.defaultArg || (pass == 0 && IsAnyLiteral(arg))) continue;
                const TypeRef& pr = *params[first + i];
                const TypeRef* fc = FuncConstraint(pr, tps);
                if (UntypedLambda(arg) && (pr.kind == TypeRef::Kind::Func || fc)) continue;  // after the others (below)
                if (pass == 1 && !(pr.kind == TypeRef::Kind::Named && pr.args.empty() && !got.count(pr.name) &&
                                   IsTypeParamName(pr.name, tps)))
                    continue;  // a literal for a parameter of a named type (`unsigned long n`) is checked against it later
                pre[i] = Check(arg, nullptr);
                if (fc) {  // `F: (T) => R` given a lambda or a function: F is its own type (a copy per lambda, X12)
                    Unify(*fc, pre[i], tps, gms, got);
                    if (const Type* lt = LambdaTypeFor(arg, pre[i])) pre[i] = arg.ty = lt;
                }
                Unify(pr, pre[i], tps, gms, got);
            }
            if (pass == 0) ResultPlaceTypes(tps, gms, resultPat, resultWant, got);  // before literals decide (note 151)
        }
        // round E6: a lambda whose parameter types are left out (`(x) => x > 3`) gets them from the parameter's function
        // type once the other arguments have told what its type parameters are; its result then tells the rest
        // (`Convert((x) => x * 2.0)` makes U a double). Left to right, so one lambda's result can serve the next.
        for (std::size_t i = 0; i < nargs && first + i < params.size(); ++i) {
            Expr& arg = *e.kids[i + 1];
            const TypeRef* fc = FuncConstraint(*params[first + i], tps);
            const TypeRef& pr = fc ? *fc : *params[first + i];
            if (pre[i] || arg.defaultArg || !UntypedLambda(arg) || pr.kind != TypeRef::Kind::Func) continue;
            std::map<std::string, const Type*> b = outer ? *outer : std::map<std::string, const Type*>{};
            for (const auto& g : got) b[g.first] = g.second;
            std::vector<const Type*> hint;
            bool known = true;
            for (const auto& a : pr.args) {
                if (MentionsUnbound(*a, tps, got)) {
                    known = false;
                    break;
                }
                const auto* saved = bind;
                bind = &b;
                try {
                    hint.push_back(Resolve(*a, gms));
                } catch (...) {
                    bind = saved;
                    throw;
                }
                bind = saved;
            }
            if (!known) continue;  // left for OS2053 below
            lambdaHint_ = &hint;
            pre[i] = Check(arg, nullptr);
            lambdaHint_ = nullptr;
            Unify(pr, pre[i], tps, gms, got);
            if (fc) {
                if (const Type* lt = LambdaTypeFor(arg, pre[i])) pre[i] = arg.ty = lt;
                Unify(*params[first + i], pre[i], tps, gms, got);
            }
        }
        ResultPlaceTypes(tps, gms, resultPat, resultWant, got);
        for (const TypeParam& tp : tps) {
            auto it = got.find(tp.name);
            if (it == got.end() && tp.constDefault) {  // design note 123: `Mark()` with `const char C = '-'`
                targs.push_back(DefaultTypeArg(tps, targs, gms, shown));
                continue;
            }
            if (it == got.end())
                Fail("OS2053", callee.line, callee.col,
                     "cannot tell what `" + tp.name + "` is for `" + shown + "`: write " + shown + "<" + ParamList(tps) + ">(..)");
            if (tp.isConst) {  // a number worked out from an argument: as the parameter's own type (design note 122)
                const Type* ct = ConstParamType(tp, gms);
                const Type* from = it->second->elem;
                if (ct->IsInt() != from->IsInt() || (!ct->IsInt() && ct != from))  // note 123: a bool is not a number
                    Fail("OS2056", callee.line, callee.col,
                         "`" + tp.name + "` of `" + shown + "` is a `const " + ct->name + "`, but the argument gives it " +
                             A(from->name) + " (" + it->second->name + ")");
                if (ct->IsInt() && !Fits(it->second->cvalue, ct))
                    Fail("OS2003", callee.line, callee.col,
                         it->second->name + " does not fit in " + ct->name + ", the type of `" + tp.name + "` of `" + shown + "`");
                targs.push_back(ConstArgOf(ct, it->second->cvalue));
                continue;
            }
            targs.push_back(it->second);
        }
        return targs;
    }

    // Design note 151: what the arguments (other than bare literals) leave open, the place the result goes may tell
    // (`long x = Make()`, `List<int> xs = Empty()`, `long big = Id(3000000000)`); an argument that is not a literal wins
    // where both speak, and a mismatch is reported at the argument as before.
    void ResultPlaceTypes(const std::vector<TypeParam>& tps, const ModScope& gms, const TypeRef* resultPat,
                          const Type* resultWant, std::map<std::string, const Type*>& got) {
        if (!resultPat || !resultWant || resultWant == voidT) return;
        for (const TypeParam& tp : tps)
            if (!got.count(tp.name) && !tp.isConst) {
                std::map<std::string, const Type*> fromResult;
                Unify(*resultPat, resultWant, tps, gms, fromResult);
                for (const auto& kv : fromResult) got.emplace(kv.first, kv.second);
                return;
            }
    }
    static bool IsTypeParamName(const std::string& name, const std::vector<TypeParam>& tps) {
        for (const TypeParam& tp : tps)
            if (tp.name == name) return true;
        return false;
    }
    // A lambda with a parameter whose type is left out (round E6: worked out from the parameter it is given to).
    static bool UntypedLambda(const Expr& e) {
        if (e.kind != ExprKind::Lambda || !e.lambda) return false;
        for (const Param& p : e.lambda->params)
            if (!p.type) return true;
        return false;
    }
    // Whether `t` names a type parameter of `tps` that `got` has not worked out yet.
    static bool MentionsUnbound(const TypeRef& t, const std::vector<TypeParam>& tps, const std::map<std::string, const Type*>& got) {
        if (t.kind == TypeRef::Kind::Named && t.args.empty())
            for (const TypeParam& tp : tps)
                if (tp.name == t.name && !got.count(tp.name)) return true;
        if (t.elem && MentionsUnbound(*t.elem, tps, got)) return true;
        for (const auto& a : t.args)
            if (a && MentionsUnbound(*a, tps, got)) return true;
        return false;
    }
    const std::vector<const Type*>* lambdaHint_ = nullptr;  // round E6: the parameter types an untyped lambda gets

    // The instance of the generic function (or, round E6, generic method: `method`, whose struct's type parameters are
    // bound already) that a call uses: the arguments counted, the type arguments written or worked out from them (the
    // arguments checked on the way are left in `pre`).
    int GenericCall(Expr& e, int idx, const Expr& callee, const std::string& shown, std::vector<const Type*>& pre, bool method,
                    const Type* want = nullptr) {
        const FuncInfo& tp = P.funcs[static_cast<std::size_t>(idx)];
        const std::size_t nargs = e.kids.size() - 1;
        if (nargs > tp.decl->params.size() || nargs < RequiredArgs(tp, 0))
            Fail("OS2005", callee.line, callee.col, "`" + shown + "` takes " + ArgCount(tp, 0) + ", got " + std::to_string(nargs));
        std::vector<const TypeRef*> params;
        for (const Param& p : tp.decl->params) params.push_back(p.type.get());
        const int use = ThreadUseOf(tp);
        if (tp.module == "okay.thread" && mod && mod->name != "okay.thread" && tp.name.size() > 8 &&
            tp.name.compare(tp.name.size() - 8, 8, "Throwing") == 0)
            Fail("OS2170", callee.line, callee.col,
                 "`" + tp.name + "` is what a call of `" + tp.name.substr(0, tp.name.size() - 8) + "` becomes when its "
                 "lambda can fail: call `" + tp.name.substr(0, tp.name.size() - 8) + "` (its lambda is checked there)");
        if (use && nargs > 0) {
            taskArg_ = e.kids.back().get();
            taskUse_ = use;
        }
        std::vector<const Type*> targs;
        try {
            targs = TypeArgsOf(e, callee, tp.decl->typeParams, params, 0, ScopeOf(tp.module), method ? tp.display : tp.name,
                               pre, method ? &tp.tbind : nullptr, tp.decl->result.get(), want);
        } catch (...) {
            taskArg_ = nullptr;
            throw;
        }
        taskArg_ = nullptr;
        if (use && nargs > 0) idx = ThreadLambda(e, idx, use, targs);
        if (tp.module == "okay.thread" && tp.name == "RunOwned" && targs.size() == 2 && targs[0] == voidT) {
            const ModScope* ts = FindScope("okay.thread");  // `spawn () => ..` of a lambda that gives nothing
            auto f = ts ? ts->funcs.find("RunOwnedNothing") : decltype(ts->funcs.end()){};
            if (!ts || f == ts->funcs.end()) Fail("OS2001", e.line, e.col, "okay.thread has no RunOwnedNothing");
            idx = f->second;
            targs.erase(targs.begin());
        }
        InstanceDepthCheck(e, idx, targs);
        const int inst = InstFunc(idx, targs, Where(callee));
        if (use) {  // a ..Throwing twin is shown in messages and traces by the name the program wrote (Gather, Each, ..)
            std::string& d = P.funcs[static_cast<std::size_t>(inst)].display;
            const std::size_t at = d.find("Throwing");
            if (at != std::string::npos) d.erase(at, 8);
        }
        return inst;
    }

    // ---- structured threads (design note 71): okay.thread's Gather, Each, Scope and Tasks.Start run a lambda on
    // threads that end before the call (or the Scope) does, so the lambda may read the caller's variables in place. The
    // checker makes that safe where the lambda is written: what it uses from outside is read only while it runs
    // (OS2171), Shareable (OS2172), and for Tasks.Start not a name of the Scope's own lambda, which returns before the
    // Scope waits (OS2173). Every function it can reach is searched for module variables (the race check of `spawn`).
    // A lambda that throws makes the call one of the ..Throwing twins, which throw the first error once all have ended.
    enum ThreadUse { kUseNone = 0, kUseGather, kUseEach, kUseStart, kUseScope };
    const Expr* taskArg_ = nullptr;
    int taskUse_ = 0;
    static int ThreadUseOf(const FuncInfo& tp) {
        if (tp.module != "okay.thread") return kUseNone;
        if (tp.name == "Gather") return kUseGather;
        if (tp.name == "Each") return kUseEach;
        if (tp.name == "Scope") return kUseScope;
        if (tp.name == "Start" && tp.methodOf >= 0) return kUseStart;
        return kUseNone;
    }
    static const char* ThreadUseName(int use) {
        return use == kUseGather ? "thread.Gather" : use == kUseEach ? "thread.Each" : use == kUseScope ? "thread.Scope"
                                                                                                       : "Tasks.Start";
    }
    // A variable a task may read while other threads read it too: Shareable, where a view (a string_view, a slice) is
    // fine because what it looks into belongs to the caller, which waits (or only reads, in a Scope's lambda).
    bool scopedViews_ = false;
    bool TaskShareable(const Type* t, std::string& why) {
        scopedViews_ = true;
        const bool ok = Shareable(t, why);
        scopedViews_ = false;
        return ok;
    }
    // `name` (variable ov of the lambda that frame k is written in) used by a lambda given to Tasks.Start: refused when
    // that lambda is a Scope's own lambda or inside one, whose variables are gone before the Scope waits for the task.
    void ScopeLocalCheck(std::size_t k, int ov, const std::string& name) {
        const FuncInfo* outer = frames[k].outside.fn;
        if (std::find(outer->capVars.begin(), outer->capVars.end(), ov) != outer->capVars.end()) return;  // from outside
        for (std::size_t j = 0; j < k; ++j)
            if (frames[j].task == kUseScope) {
                Fail("OS2173", capLine_, capCol_,
                     "a task started with Start uses `" + name + "`, a variable of the Scope's own lambda, which ends "
                     "before the Scope waits for its tasks: declare `" + name + "` before thread.Scope (or give the value "
                     "to the task with Gather)");
            }
    }
    int capLine_ = 0, capCol_ = 0;
    // After the arguments of a call of Gather, Each, Scope or Start are checked (targs worked out): the lambda's checks,
    // and the ..Throwing twin (an error type E before the lambda's type F) for a lambda that throws.
    int ThreadLambda(Expr& e, int idx, int use, std::vector<const Type*>& targs) {
        Expr& arg = *e.kids.back();
        const std::string what = ThreadUseName(use);
        const Type* lt = arg.ty;
        if (!lt || lt->kind != Type::Kind::Func || lt->lambdaFn < 0)
            FailAt("OS2170", arg, "`" + what + "` takes a lambda written here or a function's name: it runs on other "
                                  "threads, and only there can the checker see what it uses (a function value in a "
                                  "variable, or an `own` lambda that every thread would share, cannot be checked)");
        const int lf = lt->lambdaFn;
        const FuncInfo& lfi = P.funcs[static_cast<std::size_t>(lf)];
        std::string rwhy;
        if (use == kUseGather && lfi.result && lfi.result != voidT && !Transferable(lfi.result, rwhy))
            FailAt("OS2175", arg, "each task's result comes back from its thread to the caller of thread.Gather, and " +
                                      A(lfi.result->name) + " cannot: " + rwhy);
        if (arg.kind == ExprKind::Lambda && use != kUseScope)  // (the Scope's own lambda runs on this thread)
            for (const auto& c : arg.kids) {
                std::string why;
                if (c && c->ty && !TaskShareable(c->ty, why))
                    FailAt("OS2172", *c, "the lambda given to " + what + " uses `" + c->text + "`, which threads would read "
                                         "at the same time, and " + A(c->ty->name) + " cannot be shared: " + why);
            }
        if (use != kUseScope) {  // the Scope's own lambda runs on this thread; what it starts is checked at its Start
            spawnAt_.push_back({lf, fn ? fn->file : mod->file, arg.line, what});
            P.usesThreads = true;
        }
        const Type* err = P.funcs[static_cast<std::size_t>(lf)].error;
        if (!err) return idx;
        if (use == kUseStart) {  // the error comes out of the Scope: its lambda throws it, from here, outside any `try`
            const bool inScope = !frames.empty() && frames.back().task == kUseScope && fn == frames.back().lam;
            if (!inScope || !tries.empty())
                FailAt("OS2174", arg, "a task that can fail (" + err->name + ") is started only in the Scope's own lambda, "
                                      "outside any `try` block: its error comes out of thread.Scope once every task has ended");
            if (fn->error && fn->error != err)
                FailAt("OS2174", arg, "this task fails with " + err->name + ", and the Scope's lambda already fails with " +
                                      fn->error->name + ": a Scope throws one error type");
            fn->error = err;
        }
        const std::string twin = std::string(P.funcs[static_cast<std::size_t>(idx)].name) + "Throwing";
        int t = -1;
        const FuncInfo& tp = P.funcs[static_cast<std::size_t>(idx)];
        if (tp.methodOf >= 0) {
            const auto& ms = P.structs[static_cast<std::size_t>(tp.methodOf)].methods;
            if (ms.count(twin)) t = ms.at(twin);
        } else if (const ModScope* ts = FindScope("okay.thread")) {
            auto f = ts->funcs.find(twin);
            if (f != ts->funcs.end()) t = f->second;
        }
        if (t < 0) FailAt("OS2001", arg, "okay.thread has no " + twin);
        targs.insert(targs.end() - 1, err);
        return t;
    }
    // ---- named arguments (owner point 8, design note 75)
    // `F(1, height: 4)`: the arguments put in parameter order, each named one where its parameter is, a parameter left
    // out before the last one given taking its default value (as FillDefaults does after it), so the call is the same
    // tree a positional call gives (the same code). `params` are the parameters after `this`. The arguments run in
    // parameter order: when named ones are written in another order, two of them that call something would run in an
    // order other than written, which is refused (OS2197).
    void NameArgs(Expr& e, const std::vector<const Param*>& params, const std::string& shown, int line, int col) {
        if (e.argNames.empty()) return;
        const std::size_t nargs = e.kids.size() - 1;
        std::vector<std::unique_ptr<Expr>> slot(params.size());
        std::vector<int> written(params.size(), -1);
        auto list = [&] {
            std::string out;
            for (std::size_t k = 0; k < params.size(); ++k) out += (k ? ", " : "") + params[k]->name;
            return out.empty() ? std::string("none") : out;
        };
        bool named = false;
        for (std::size_t i = 0; i < nargs; ++i) {
            const std::string n = i < e.argNames.size() ? e.argNames[i] : std::string();
            const int nl = i < e.argNameLines.size() ? e.argNameLines[i] : e.kids[i + 1]->line;
            const int nc = i < e.argNameCols.size() ? e.argNameCols[i] : e.kids[i + 1]->col;
            if (n.empty()) {
                if (named)
                    Fail("OS2195", nl, nc, "a value without a name cannot follow a named one (in the call of `" + shown +
                                               "`): name it too, or put it before the named ones");
                if (i >= params.size())
                    Fail("OS2005", line, col, "`" + shown + "` takes " + Plural(params.size(), "argument") + ", got " +
                                                  std::to_string(nargs));
                slot[i] = std::move(e.kids[i + 1]);
                written[i] = static_cast<int>(i);
                continue;
            }
            named = true;
            std::size_t at = params.size();
            for (std::size_t k = 0; k < params.size(); ++k)
                if (params[k]->name == n) at = k;
            if (at == params.size()) {
                std::vector<std::string> names;
                for (const Param* pp : params) names.push_back(pp->name);
                FailMeant("OS2193", nl, nc, "`" + shown + "` has no parameter `" + n + "` (its parameters: " + list() + ")", n, names);
            }
            if (slot[at])
                Fail("OS2194", nl, nc, "`" + n + "` is given twice in the call of `" + shown + "`" +
                                           (written[at] < static_cast<int>(i) && (e.argNames.size() <= static_cast<std::size_t>(written[at]) ||
                                                                                  e.argNames[static_cast<std::size_t>(written[at])].empty())
                                                ? " (argument " + std::to_string(written[at] + 1) + " is its value, by position)"
                                                : ""));
            slot[at] = std::move(e.kids[i + 1]);
            written[at] = static_cast<int>(i);
        }
        for (std::size_t a = 0; a < params.size(); ++a)
            for (std::size_t b = a + 1; b < params.size(); ++b)
                if (written[a] > written[b] && written[b] >= 0 && CallsSomething(*slot[a]) && CallsSomething(*slot[b])) {
                    const std::size_t w = static_cast<std::size_t>(written[a]);
                    Fail("OS2197", e.argNameLines[w], e.argNameCols[w],
                         "`" + params[a]->name + "` comes before `" + params[b]->name + "` in `" + shown + "`, so its value is "
                         "worked out first, though it is written after: both call something, so write them in the "
                         "parameters' order (or put one in a variable first)");
                }
        std::size_t end = 0;
        for (std::size_t k = 0; k < params.size(); ++k)
            if (slot[k]) end = k + 1;
        for (std::size_t k = 0; k < end; ++k) {
            if (slot[k]) continue;
            if (!params[k]->def)
                Fail("OS2196", line, col, "the call of `" + shown + "` gives no value for `" + params[k]->name +
                                              "`, which has no default value");
            slot[k] = CloneExpr(params[k]->def.get());
            slot[k]->defaultArg = true;
        }
        e.kids.resize(1);
        for (std::size_t k = 0; k < end; ++k) e.kids.push_back(std::move(slot[k]));
        e.argNames.clear();
        e.argNameLines.clear();
        e.argNameCols.clear();
    }
    static bool CallsSomething(const Expr& e) {
        if (e.kind == ExprKind::Call) return true;
        for (const auto& k : e.kids)
            if (k && CallsSomething(*k)) return true;
        return false;
    }
    static std::vector<const Param*> ParamsOf(const FuncDecl& d) {
        std::vector<const Param*> out;
        for (const Param& p : d.params) out.push_back(&p);
        return out;
    }
    // OS2196 for a call whose arguments have names its callee cannot take (a function value, a built-in).
    [[noreturn]] void NoNames(const Expr& e, const std::string& what) {
        std::size_t i = 0;
        while (i < e.argNames.size() && e.argNames[i].empty()) ++i;
        Fail("OS2196", i < e.argNameLines.size() ? e.argNameLines[i] : e.line, i < e.argNameCols.size() ? e.argNameCols[i] : e.col,
             what + " takes its arguments by position only: leave out `" + (i < e.argNames.size() ? e.argNames[i] : "") + ":`");
    }

    const Type* callWant_ = nullptr;  // the type the place of the call being checked wants (null: none), for its result
    const Type* CallFunction(Expr& e, int idx, const Expr& callee, const std::string& name) {
        const Type* want = callWant_;
        callWant_ = nullptr;
        NameArgs(e, ParamsOf(*P.funcs[static_cast<std::size_t>(idx)].decl), name, callee.line, callee.col);
        std::size_t nargs = e.kids.size() - 1;
        std::vector<const Type*> pre;
        if (P.funcs[static_cast<std::size_t>(idx)].isGeneric) {
            idx = GenericCall(e, idx, callee, name, pre, false, want);
        } else if (!callee.typeArgs.empty()) {
            Fail("OS2056", callee.line, callee.col, "`" + name + "` takes no type arguments");
        }
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(idx)];
        if (g.isUnsafe && unsafeDepth == 0)
            Fail("OS2009", callee.line, callee.col, "calling the unsafe function `" + name + "` needs an `unsafe` block");
        if ((nargs > g.decl->params.size() && !g.decl->variadic) || nargs < RequiredArgs(g, 0))
            Fail("OS2005", callee.line, callee.col,
                 "`" + name + "` takes " + (g.decl->variadic ? "at least " : "") + ArgCount(g, 0) + ", got " +
                     std::to_string(nargs));
        FillDefaults(e, g, 0);
        Args(e, g, 0, callee, &pre);
        ExclusiveCheck(e, nullptr, !g.cAbi && !g.isExtern);
        ViewCallCheck(e, g, 0);
        idx = Specialize(e, idx, 0);  // round E6 (X12)
        e.callee = idx;
        return P.funcs[static_cast<std::size_t>(idx)].result;
    }

    const Type* Cast(Expr& e) {
        const Type* to = Resolve(*e.type, *mod);
        Expr& k = *e.kids[0];
        const Type* from = nullptr;
        if (!IsLiteralConst(k) && !IsFloatLiteralConst(k)) {
            const Type* kt = Check(k, nullptr);
            k.prechecked = true;
            if (kt->kind == Type::Kind::Iface) {
                Check(k, nullptr);  // (its annotations stand)
                return IfaceCast(e, to);
            }
        }
        if (IsLiteralConst(k)) {
            // A literal converted with `as` takes the target type when it fits, else the widest that holds it.
            i128 v = Eval(k, i64);
            if (to->IsChar()) {
                if (!ValidChar(v)) FailAt("OS2003", k, Dec(v) + " is not a valid character");
                from = u32;
            } else {
                from = to->IsInt() && Fits(v, to) ? to : Fits(v, i64) ? i64 : u64;
            }
            ConstAt(k, from);
        } else {
            from = Check(k, nullptr);
        }
        if (from == to) return to;
        if (IsDynamic(from)) return DynamicCast(e, to);
        if (IsDynamic(to)) {  // `x as dynamic`: the dynamic that holds x
            std::unique_ptr<Expr> kid = std::move(e.kids[0]);
            ToDynamic(*kid, from);
            e = std::move(*kid);
            return e.ty;
        }
        if (from->kind == Type::Kind::Param || to->kind == Type::Kind::Param) {
            // round E2: between a math.Number type parameter and a number (or another such parameter)
            const Type* p = from->kind == Type::Kind::Param ? from : to;
            const Type* other = p == from ? to : from;
            NeedParam(p, kNumber, "`as`", e.line, e.col);
            if (other->IsInt() || other->IsFloat() || ParamMeets(other, kNumber)) return to;
            Fail("OS2016", e.line, e.col, "cannot convert " + from->name + " to " + to->name + " with `as`");
        }
        if (from->IsPlainEnum() && to->IsInt()) return to;  // a case's number
        if (to->kind == Type::Kind::Enum)
            Fail("OS2016", e.line, e.col, "cannot convert " + from->name + " to " + to->name + " with `as`: name one of its cases");
        bool fromInt = from->IsInt() || from == boolT;
        if (to->IsInt() && fromInt) return to;
        if (to->IsInt() && from->IsFloat()) return to;
        if (to->IsFloat() && (from->IsInt() || from->IsFloat())) return to;
        if (to->IsChar() && (from == u32 || from == u8)) return to;
        if (to == u32 && from->IsChar()) return to;
        if ((to->IsChar() && from->IsInt()) || (from->IsChar() && to->IsInt()))
            Fail("OS2016", e.line, e.col,
                 "cannot convert " + from->name + " to " + to->name + " with `as`: go through unsigned int first");
        if (to->kind == Type::Kind::CFunc || from->kind == Type::Kind::CFunc) return CFuncCast(e, from, to);
        bool ptrInt = (to->kind == Type::Kind::Ptr && (from->IsInt() || from->kind == Type::Kind::Ptr)) ||
                      (to->IsInt() && from->kind == Type::Kind::Ptr);
        if (ptrInt) {
            if (unsafeDepth == 0)
                Fail("OS2009", e.line, e.col, "converting between pointers and integers needs an `unsafe` block");
            return to;
        }
        Fail("OS2016", e.line, e.col, "cannot convert " + from->name + " to " + to->name + " with `as`");
    }
    // `addr as extern "C" (T) => R` and back (design note 60): a C function pointer made from an address a loader gave
    // (dlsym, GetProcAddress) or read from a table of function pointers (a COM object's), and its address as a pointer
    // or a 64-bit whole number (to compare with 0). Unsafe: nothing checks that the code there takes these arguments.
    // One C function pointer type may also be turned into another (C allows it; the call must match the code).
    const Type* CFuncCast(const Expr& e, const Type* from, const Type* to) {
        auto address = [&](const Type* t) {
            return t->kind == Type::Kind::Ptr || t->kind == Type::Kind::CFunc || (t->IsInt() && t->size == 8);
        };
        if (!address(from) || !address(to))
            Fail("OS2016", e.line, e.col,
                 "cannot convert " + from->name + " to " + to->name +
                     " with `as`: a C function pointer converts only to and from a pointer, an unsigned long or a long, or another "
                     "C function pointer");
        if (unsafeDepth == 0)
            Fail("OS2009", e.line, e.col,
                 "converting an address to or from a C function pointer needs an `unsafe` block (nothing checks the "
                 "code there takes these arguments)");
        return to;
    }


    // ---- round E2, generic maths (2026-12-05; design note 66). Our own design, from the language's generics and
    // interfaces (design note 2.3) and general compiler ideas: constraints that the built-in types meet, a type choice
    // made per instance, and `Self`.

    // A number literal where a type parameter's value is wanted (a body checked against its constraints): a whole
    // number needs math.Number, a float literal math.Floating. Each instance checks that the value fits its type.
    const Type* ParamLiteral(Expr& e, const Type* t) {
        const bool isFloat = IsFloatLiteralConst(e);
        if (!ParamMeets(t, isFloat ? kFloating : kNumber))
            FailAt("OS2124", e, std::string("a ") + (isFloat ? "float" : "number") + " literal where " + A(t->name) +
                                    " is wanted needs `" + t->name + ": " + BuiltinName(isFloat ? kFloating : kNumber) +
                                    "` (a type parameter has only what its constraints give)");
        if (isFloat) EvalFloat(e, f64T);
        else Eval(e, i64);
        e.ty = t;
        e.isConst = false;  // its value is the instance's (not folded here)
        return t;
    }
    // An operator on values of a type parameter, in a body checked against its constraints: the other side is a value
    // of the same parameter or a literal; comparisons need Ordered, + - * / math.Number, the integer operators
    // math.Integer (shifts take any integer on the right).
    const Type* ParamBinary(Expr& e, const Type* want) {
        Expr& l = *e.kids[0];
        Expr& r = *e.kids[1];
        const std::string& op = e.op;
        const bool shift = op == "<<" || op == ">>";
        const bool leftIsOther = IsAnyLiteral(l) && !shift;  // a shift's left side is the type (and may be a literal)
        const Type* t = leftIsOther ? Check(r, nullptr) : Check(l, nullptr);
        if (t->kind != Type::Kind::Param) FailAt("OS2012", e, "`" + op + "` mixes " + t->name + " and a type parameter");
        Expr& other = leftIsOther ? l : r;
        const Type* o = shift ? Check(other, nullptr) : Check(other, t);
        const bool cmp = op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=";
        if (shift) {
            if (!o->IsInt()) FailAt("OS2002", other, "expected an integer, found " + o->name);
        } else if (o != t) {
            Fail("OS2012", e.line, e.col, "`" + op + "` " + (cmp ? "compares " : "mixes ") + t->name + " and " + o->name);
        }
        if (cmp) {
            NeedParam(t, kOrdered, "`" + op + "`", e.line, e.col);
            return boolT;
        }
        if (op == "+" || op == "-" || op == "*" || op == "/") NeedParam(t, kNumber, "`" + op + "`", e.line, e.col);
        else NeedParam(t, kInteger, "`" + op + "`", e.line, e.col);
        (void)want;
        return t;
    }

    // `when T == float { } else { }` (ModuleAst TypeChoice): 1 when the condition holds for this instance's type
    // arguments, 0 when not, -1 when it cannot be told (a body checked once against its constraints, where T is only
    // a type parameter).
    int ChoiceHolds(const Expr& c) {
        if (c.kind == ExprKind::Bool) return c.boolValue ? 1 : 0;
        if (c.kind == ExprKind::Unary) {
            int v = ChoiceHolds(*c.kids[0]);
            return v < 0 ? -1 : 1 - v;
        }
        if (c.op == "&&" || c.op == "||") {
            int a = ChoiceHolds(*c.kids[0]), b = ChoiceHolds(*c.kids[1]);
            if (c.op == "&&") return a == 0 || b == 0 ? 0 : a < 0 || b < 0 ? -1 : 1;
            return a == 1 || b == 1 ? 1 : a < 0 || b < 0 ? -1 : 0;
        }
        if (!c.type && c.kind == ExprKind::Binary && c.kids.size() == 2) return ConstChoiceHolds(c);
        const Expr& name = *c.kids[0];
        auto it = bind ? bind->find(name.text) : decltype(bind->end()){};
        if (!bind || it == bind->end())
            Fail("OS2123", name.line, name.col, "`" + name.text + "` is not a type parameter of this generic, so `when` cannot "
                                                "test it");
        const Type* t = it->second;
        if (c.op == ":") {  // round E4: T meets the interface or the built-in constraint (math.Integer, Ordered ...)
            const Type* in = Constraint(*c.type, *mod);
            if (t->kind == Type::Kind::Param) return -1;
            if (t->kind == Type::Kind::Struct) Implements(t->structId);
            return HasIface(t, in->ifaceId) ? 1 : 0;
        }
        const TypeRef& u = *c.type;
        if (u.kind == TypeRef::Kind::Named && u.args.empty() && u.name == "enum") {  // round E4: a plain enum
            if (t->kind == Type::Kind::Param) return -1;
            return t->IsPlainEnum() == (c.op == "==") ? 1 : 0;
        }
        if (u.kind == TypeRef::Kind::Named && u.args.empty()) {  // round E4: a generic type's name alone: any instance
            const int sid = FindNamed(u.name, *mod, kFindStruct, u.line, u.col);
            const int eid = sid < 0 ? FindNamed(u.name, *mod, kFindEnum, u.line, u.col) : -1;
            if (sid >= 0 ? P.structs[static_cast<std::size_t>(sid)].isGeneric : eid >= 0 && P.enums[static_cast<std::size_t>(eid)].isGeneric) {
                if (t->kind == Type::Kind::Param) return -1;
                bool v = false;
                if (sid >= 0 && t->kind == Type::Kind::Struct) v = P.structs[static_cast<std::size_t>(t->structId)].templ == sid;
                if (eid >= 0 && t->kind == Type::Kind::Enum) v = P.enums[static_cast<std::size_t>(t->enumId)].templ == eid;
                return v == (c.op == "==") ? 1 : 0;
            }
        }
        const Type* other = Resolve(u, *mod);
        if (t->kind == Type::Kind::Param && t != other) return -1;
        return (t == other) == (c.op == "==") ? 1 : 0;
    }
    // `when N == 4`, `when N % 2 == 1`, `when Strict` (design note 123): a `const` type parameter of this copy compared
    // with a value known while compiling. Whole numbers compare with all six operators, chars too (by code point),
    // bools with `==` and `!=`.
    int ConstChoiceHolds(const Expr& c) {
        const Expr& l = *c.kids[0];
        const Expr& r = *c.kids[1];
        const Type* lt = nullptr;
        if (l.kind == ExprKind::Name)
            if (const Type* cv = ConstParamValue(l.text)) lt = cv->elem;
        if (!lt) lt = i64;  // arithmetic on a whole-number parameter (`N % 2`)
        i128 a = 0, b = 0;
        if (lt->IsInt()) {
            if (r.kind == ExprKind::Bool || r.kind == ExprKind::Char)
                FailAt("OS2012", c, "`when` compares " + lt->name + " and " +
                                         (r.kind == ExprKind::Bool ? "bool" : "char") +
                                         (r.kind == ExprKind::Bool && c.op == "==" && r.line == l.line && r.col == l.col
                                              ? ": `" + l.text + "` is a whole number, compare it (`when " + l.text + " == 4`)"
                                              : std::string()));
            sizeWhat_ = "a `when` on a `const` type parameter";
            struct Back {
                std::string& w;
                ~Back() { w = "an array size"; }
            } back{sizeWhat_};
            a = SizeConst(l, *mod);
            b = SizeConst(r, *mod);
        } else {
            const std::string need = "`" + l.text + "` is " + A(lt->name) + ": compare it with " +
                                     (lt == boolT ? "true, false or a bool constant" : "a character or a char constant");
            a = ConstScalar(l, *mod, lt, need);
            b = ConstScalar(r, *mod, lt, need);
            if (lt == boolT && c.op != "==" && c.op != "!=")
                FailAt("OS2012", c, "`" + c.op + "` does not compare bools: `when` tests a bool parameter with `==`, `!=` or alone");
        }
        const bool v = c.op == "==" ? a == b : c.op == "!=" ? a != b : c.op == "<" ? a < b : c.op == ">" ? a > b
                       : c.op == "<=" ? a <= b : a >= b;
        return v ? 1 : 0;
    }
    // The block of the first condition that holds is kept in place of the statement, and checked (and later compiled)
    // as a block of its own; the others are neither, so each may use what only its own type has.
    void TypeChoice(Stmt& s) {
        std::unique_ptr<Stmt>* owner = nullptr;
        bool chain = true, decided = true, hasElse = false;
        for (Stmt* at = &s; chain;) {
            int v = ChoiceHolds(*at->choice);
            if (v < 0) {
                decided = false;
                for (Stmt* k = at; k && k->kind == StmtKind::TypeChoice; k = k->elseS.get())
                    hasElse = k->elseS && k->elseS->kind != StmtKind::TypeChoice;
                break;
            }
            if (v == 1) {
                owner = &at->thenS;
                break;
            }
            if (!at->elseS) break;
            if (at->elseS->kind != StmtKind::TypeChoice) {
                owner = &at->elseS;
                break;
            }
            at = at->elseS.get();
        }
        if (!decided) {
            // checked against its constraints only (no instance): which block runs is not known, so none is checked
            // here; each instance checks its own. With an `else` every path is one of the blocks.
            if (hasElse) flow.dead = true;
            return;
        }
        std::unique_ptr<Stmt> kept = owner ? std::move(*owner) : nullptr;
        s.kind = StmtKind::Block;
        s.choice.reset();
        s.thenS.reset();
        s.elseS.reset();
        s.body.clear();
        if (kept) s.body.push_back(std::move(kept));
        BlockStmts(s);
    }

    // ---- round E3, reflection (2026-12-05; design note 67). Our own design, from the language's own rules (interfaces
    // with default bodies, `when`, a generic checked per instance) and general compiler ideas (code made from a type's
    // fields while compiling, unrolled before lowering, so the result is the code a person would write by hand).

    // -- attributes: `attribute name` declarations, and the compiler's own @packed and @align(n)
    struct AttrInfo {
        std::string name, module;
        bool isPublic = false;
        bool wordsListed = false;  // round E4: `attribute json(skip, required)`, the plain words it takes
        std::vector<std::string> words;
    };
    static constexpr int kAttrPacked = -10, kAttrAlign = -11;
    // round E4: `@zeroable` before a struct with a constructor: all-zero bytes are a value of it too (string's is the empty
    // text), so a struct holding one can start as zeros (`Cookie()`, what okay.json's reader starts from)
    static constexpr int kAttrZeroable = -12;
    // design note 122: `@c_layout` before a struct: its layout is C's (the compiler checks every field has a C type)
    static constexpr int kAttrCLayout = -13;
    std::vector<AttrInfo> attrInfos_;

    void DeclareAttributes(ModScope& ms, const ModuleFile& file) {
        for (const AttributeDecl& d : file.attributes) {
            if (d.name == "packed" || d.name == "align" || d.name == "c_layout")
                Fail("OS2130", d.line, d.col, "`@" + d.name + "` is the compiler's own attribute: choose another name");
            if (ms.attrs.count(d.name)) Fail("OS2004", d.line, d.col, "the attribute `" + d.name + "` is already declared");
            ms.attrs[d.name] = static_cast<int>(attrInfos_.size());
            attrInfos_.push_back(AttrInfo{d.name, ms.name, d.isPublic, d.wordsListed, d.words});
        }
    }
    // What `@name` stands for where the module `ms` writes it: the compiler's own, the module's, a public one of an
    // imported module (or the prelude), or `@alias.name`.
    int FindAttribute(const std::string& name, const ModScope& ms, int line, int col) {
        if (name == "packed") return kAttrPacked;
        if (name == "align") return kAttrAlign;
        if (name == "zeroable") return kAttrZeroable;
        if (name == "c_layout") return kAttrCLayout;
        auto visible = [&](const ModScope& o, const std::string& plain) {
            auto f = o.attrs.find(plain);
            if (f == o.attrs.end()) return -1;
            return &o == &ms || attrInfos_[static_cast<std::size_t>(f->second)].isPublic ? f->second : -1;
        };
        const std::size_t dot = name.rfind('.');
        if (dot != std::string::npos) {
            auto imp = ms.imports.find(name.substr(0, dot));
            if (imp == ms.imports.end() || imp->second == kArchModule)
                Fail("OS2130", line, col, "unknown attribute `@" + name + "`: `" + name.substr(0, dot) + "` is not an imported module");
            int a = visible(ScopeOf(imp->second), name.substr(dot + 1));
            if (a < 0)
                Fail("OS2130", line, col, "unknown attribute `@" + name + "`: " + imp->second + " declares no public attribute `" +
                                              name.substr(dot + 1) + "`");
            return a;
        }
        int found = visible(ms, name);
        if (found >= 0) return found;
        for (const auto& im : ms.imports) {
            if (im.second == kArchModule) continue;
            int a = visible(ScopeOf(im.second), name);
            if (a < 0) continue;
            if (found >= 0 && found != a)
                Fail("OS2130", line, col, "`@" + name + "` is declared by more than one imported module: write `@" + im.first + "." +
                                              name + "`");
            found = a;
        }
        for (const ModScope* pre : PreludeScopes())
            if (found < 0) found = visible(*pre, name);
        if (found < 0)
            Fail("OS2130", line, col, "unknown attribute `@" + name + "`: the compiler's own are @packed, @align(n), @c_layout and @zeroable; a module "
                                      "declares others with `attribute " + name + "`");
        return found;
    }
    // Works out what an attribute is and reads its arguments (constants or plain words). `onStruct`: it stands before a
    // struct (the only place @packed and @align may go).
    void ResolveAttribute(const Attribute& a, ModScope& ms, bool onStruct) {
        a.resolved = FindAttribute(a.name, ms, a.line, a.col);
        a.words.assign(a.args.size(), "");
        a.argKinds.assign(a.args.size(), 0);
        a.values.assign(a.args.size(), 0);
        ModScope* savedMod = mod;
        mod = &ms;
        for (std::size_t i = 0; i < a.args.size(); ++i) {
            Expr& x = *a.args[i];
            if (x.kind == ExprKind::Name && x.qual.empty() && !ms.consts.count(x.text)) {
                a.words[i] = x.text;  // a plain word: `@json(skip)`
            } else if (x.kind == ExprKind::Str) {
                a.argKinds[i] = 3;
            } else if (x.kind == ExprKind::Bool) {
                a.argKinds[i] = 2;
                a.values[i] = x.boolValue ? 1 : 0;
            } else if (IsFloatLiteralConst(x)) {
                a.argKinds[i] = 4;
            } else if (IsLiteralConst(x)) {
                a.argKinds[i] = 1;
                a.values[i] = Eval(x, i64);
            } else {
                mod = savedMod;
                FailAt("OS2130", x, "an attribute's argument is a constant (a number, a text, true or false) or a plain word");
            }
        }
        mod = savedMod;
        if (a.resolved >= 0) {  // round E4: a declared attribute that lists its words takes only those
            const AttrInfo& info = attrInfos_[static_cast<std::size_t>(a.resolved)];
            if (info.wordsListed)
                for (std::size_t i = 0; i < a.args.size(); ++i) {
                    if (a.argKinds[i] != 0 || std::find(info.words.begin(), info.words.end(), a.words[i]) != info.words.end()) continue;
                    std::string list;
                    for (std::size_t k = 0; k < info.words.size(); ++k)
                        list += (k == 0 ? "" : k + 1 == info.words.size() ? " and " : ", ") + info.words[k];
                    FailAt("OS2141", *a.args[i], "`@" + a.name + "` takes the words " + list + ", not `" + a.words[i] + "`");
                }
        }
        if (a.resolved == kAttrZeroable && (!onStruct || !a.args.empty()))
            Fail("OS2130", a.line, a.col, "`@zeroable` takes no arguments and goes before a struct (it says that zero bytes "
                                          "are a value of it)");
        if (a.resolved == kAttrCLayout) {
            if (!onStruct)
                Fail("OS2130", a.line, a.col, "`@c_layout` gives a struct C's layout: it goes before a struct (not a class, "
                                              "a field, an enum or a function)");
            if (!a.args.empty()) Fail("OS2130", a.line, a.col, "`@c_layout` takes no arguments");
        }
        if (a.resolved == kAttrPacked || a.resolved == kAttrAlign) {
            if (!onStruct)
                Fail("OS2130", a.line, a.col, "`@" + a.name + "` changes a struct's layout: it goes before a struct (not a class, "
                                              "a field or a function)");
            if (a.resolved == kAttrPacked && !a.args.empty())
                Fail("OS2130", a.line, a.col, "`@packed` takes no arguments");
            if (a.resolved == kAttrAlign) {
                const bool ok = a.args.size() == 1 && a.argKinds[0] == 1 && a.values[0] >= 1 && a.values[0] <= 16 &&
                                (a.values[0] & (a.values[0] - 1)) == 0;
                if (!ok)
                    Fail("OS2130", a.line, a.col, "`@align(n)` takes one whole number, a power of two from 1 to 16 (the "
                                                  "stack and the heap give at most 16)");
            }
        }
    }
    void ResolveAttributes(ModScope& ms, const ModuleFile& file) {
        auto all = [&](const Attributes& list, bool onStruct) {
            for (const auto& a : list) ResolveAttribute(*a, ms, onStruct);
        };
        auto func = [&](const FuncDecl& f) { all(f.attrs, false); };
        for (const StructDecl& sd : file.structs) {
            all(sd.attrs, !sd.isClass);
            for (const FieldDecl& fd : sd.fields) all(fd.attrs, false);
            for (const FuncDecl& m : sd.methods) func(m);
        }
        for (const EnumDecl& ed : file.enums) {
            all(ed.attrs, false);
            for (const VariantDecl& v : ed.variants) {
                all(v.attrs, false);
                for (const FieldDecl& fd : v.fields) all(fd.attrs, false);
            }
        }
        for (const InterfaceDecl& id : file.interfaces) {
            all(id.attrs, false);
            for (const FuncDecl& m : id.methods) func(m);
        }
        for (const ExtendDecl& ed : file.extends)
            for (const FuncDecl& m : ed.methods) func(m);
        for (const FuncDecl& f : file.funcs) func(f);
        for (const GlobalDecl& g : file.globals) all(g.attrs, false);
    }
    static const Attribute* FindAttr(const Attributes& list, int id) {
        for (const auto& a : list)
            if (a->resolved == id) return a.get();
        return nullptr;
    }
    // `@name` or `@name(args)` asked for by okay.meta (`f.Has(@json(skip))`): whether `list` has that attribute, and,
    // when the question gives arguments, each of them among the attribute's.
    bool AttrMatches(const Attributes& list, const Attribute& want) {
        for (const auto& a : list) {
            if (a->resolved != want.resolved) continue;
            bool all = true;
            for (std::size_t i = 0; i < want.args.size() && all; ++i) {
                bool any = false;
                for (std::size_t k = 0; k < a->args.size() && !any; ++k) {
                    if (want.argKinds[i] != a->argKinds[k]) continue;
                    if (want.argKinds[i] == 0) any = want.words[i] == a->words[k];
                    else if (want.argKinds[i] == 3) any = want.args[i]->text == a->args[k]->text;
                    else if (want.argKinds[i] == 4) any = want.args[i]->text == a->args[k]->text;
                    else any = want.values[i] == a->values[k];
                }
                all = any;
            }
            if (all) return true;
        }
        return false;
    }

    // -- the code unrolled copies leave, tidied once the function is checked (only in a function where something was
    // unrolled, so the code is the one a person writes field by field): an `if` on a constant keeps its taken branch;
    // what follows a `return` or `throw` in a block goes; a block that declares nothing joins the block around it; and
    // `s.Append("a")` then `s.Append("b")` on one string variable become `s.Append("ab")`.
    int unrolled_ = 0;
    int appendFn_ = -2;  // okay.text's string.Append (-1: none)
    int AppendFn() {
        if (appendFn_ == -2) {
            appendFn_ = -1;
            for (std::size_t i = 0; i < P.structs.size(); ++i)
                if (P.structs[i].name == "string" && P.structs[i].module == "okay.text") {
                    auto m = P.structs[i].methods.find("Append");
                    if (m != P.structs[i].methods.end()) appendFn_ = m->second;
                }
        }
        return appendFn_;
    }
    // `s.Append("text")` on a local or parameter string: its variable, or -1.
    int ConstAppend(const Stmt& s) {
        if (s.kind != StmtKind::ExprStmt || !s.expr || s.expr->kind != ExprKind::Call || s.expr->builtin != 0 ||
            s.expr->callee < 0 || s.expr->callee != AppendFn() || s.expr->kids.size() != 2)
            return -1;
        const Expr& recv = *s.expr->kids[0]->kids[0];
        const Expr& arg = *s.expr->kids[1];
        if (recv.kind != ExprKind::Name || recv.var < 0 || recv.global >= 0 || arg.kind != ExprKind::Str || arg.toSlice ||
            arg.boxTo || arg.convTo)
            return -1;
        return recv.var;
    }
    static bool Declares(const Stmt& b) {
        for (const auto& k : b.body)
            if (k->kind == StmtKind::VarDecl || k->kind == StmtKind::Const || k->kind == StmtKind::Defer) return true;
        return false;
    }
    void Tidy(Stmt& s) {
        for (auto& k : s.body) Tidy(*k);
        for (Stmt* k : {s.thenS.get(), s.elseS.get(), s.loop.get(), s.init.get(), s.step.get()})
            if (k) Tidy(*k);
        for (MatchArm& a : s.arms)
            if (a.body) Tidy(*a.body);
        if (s.kind != StmtKind::Block && s.kind != StmtKind::Unsafe) return;
        std::vector<std::unique_ptr<Stmt>> out;
        std::vector<std::unique_ptr<Stmt>> todo;
        for (auto it = s.body.rbegin(); it != s.body.rend(); ++it) todo.push_back(std::move(*it));
        bool ended = false;
        while (!todo.empty() && !ended) {
            std::unique_ptr<Stmt> k = std::move(todo.back());
            todo.pop_back();
            if (k->kind == StmtKind::If && k->expr && k->expr->isConst && k->expr->ty == boolT) {
                std::unique_ptr<Stmt> taken = std::move(k->expr->value ? k->thenS : k->elseS);
                if (taken) todo.push_back(std::move(taken));
                continue;
            }
            if (k->kind == StmtKind::Block && !Declares(*k)) {
                for (auto it = k->body.rbegin(); it != k->body.rend(); ++it) todo.push_back(std::move(*it));
                continue;
            }
            const int v = ConstAppend(*k);
            if (v >= 0 && !out.empty() && ConstAppend(*out.back()) == v) {
                out.back()->expr->kids[1]->text += k->expr->kids[1]->text;
                continue;
            }
            ended = k->kind == StmtKind::Return || k->kind == StmtKind::Throw;
            out.push_back(std::move(k));
        }
        s.body = std::move(out);
    }

    // -- okay.meta: `when foreach` loops, unrolled while compiling (one copy of the body per field or case)
    struct MetaItem {
        int kind = 0;                 // 0 a struct's field, 1 an enum's case, 2 a value of one case
        const Type* owner = nullptr;  // the struct or the enum
        int index = 0;                // the field, the case, or the value in the case
        int caseIndex = -1;           // kind 2: its case
        int shown = -1;               // kind 0: its place among the fields seen here (design note 75), f.index
    };
    std::vector<MetaItem> metaItems_;  // round E4: the copies being checked now (innermost last)
    bool IsMetaAlias(const Expr& base) const {
        return base.kind == ExprKind::Name && base.qual.empty() && IsImportAlias(base.text) &&
               mod->imports.at(base.text) == "okay.meta";
    }
    // Whether an expression asks okay.meta a question (`meta.Count<T>()`, round E4: an array's size may be one).
    bool AsksMeta(const Expr& e) const {
        if (e.kind == ExprKind::Call && !e.kids.empty() && e.kids[0]->kind == ExprKind::Field && !e.kids[0]->kids.empty() &&
            IsMetaAlias(*e.kids[0]->kids[0]))
            return true;
        if (e.kind != ExprKind::Unary && e.kind != ExprKind::Binary) return false;
        for (const auto& k : e.kids)
            if (k && AsksMeta(*k)) return true;
        return false;
    }
    const FieldDecl& MetaFieldDecl(const MetaItem& it) const {
        if (it.kind == 0) return P.structs[static_cast<std::size_t>(it.owner->structId)].decl->fields[static_cast<std::size_t>(it.index)];
        const EnumInfo& en = P.enums[static_cast<std::size_t>(it.owner->enumId)];
        return en.decl->variants[static_cast<std::size_t>(it.caseIndex)].fields[static_cast<std::size_t>(it.index)];
    }
    std::string MetaName(const MetaItem& it) const {
        if (it.kind == 1) return P.enums[static_cast<std::size_t>(it.owner->enumId)].variants[static_cast<std::size_t>(it.index)].name;
        return MetaFieldDecl(it).name;
    }
    const Attributes& MetaAttrs(const MetaItem& it) const {
        if (it.kind == 1) return P.enums[static_cast<std::size_t>(it.owner->enumId)].decl->variants[static_cast<std::size_t>(it.index)].attrs;
        return MetaFieldDecl(it).attrs;
    }
    static std::unique_ptr<Expr> MetaLiteral(ExprKind k, const Expr& at, const std::string& text) {
        auto e = std::make_unique<Expr>();
        e->kind = k;
        e->line = at.line;
        e->col = at.col;
        e->text = text;
        return e;
    }
    static std::unique_ptr<Expr> MetaNumber(const Expr& at, i128 v) {
        if (v >= 0) return MetaLiteral(ExprKind::Int, at, Dec(v));
        auto neg = MetaLiteral(ExprKind::Unary, at, "");
        neg->op = "-";
        neg->kids.push_back(MetaLiteral(ExprKind::Int, at, Dec(-v)));
        return neg;
    }
    // A loop name's use `name.member(args)` (args may be empty): the call, or null when `e` is not one.
    static bool IsLoopUse(const Expr& e, const std::string& name, const char* member, std::size_t nargs) {
        if (e.kind != ExprKind::Call || e.kids.size() != nargs + 1) return false;
        const Expr& c = *e.kids[0];
        return c.kind == ExprKind::Field && c.text == member && c.kids[0]->kind == ExprKind::Name && c.kids[0]->qual.empty() &&
               c.kids[0]->text == name;
    }
    // The single expression of a lambda written `(f) => expr`.
    static Expr* LambdaValue(Expr& lam) {
        if (lam.kind != ExprKind::Lambda || !lam.lambda || lam.lambda->params.size() != 1 || !lam.lambda->body ||
            lam.lambda->body->body.size() != 1 || lam.lambda->body->body[0]->kind != StmtKind::Return ||
            !lam.lambda->body->body[0]->expr)
            return nullptr;
        return lam.lambda->body->body[0]->expr.get();
    }
    // One copy of `(f) => value` per field (kind 0) or per value of case `ci` (kind 2), for a struct literal or a case.
    std::vector<std::unique_ptr<Expr>> MetaValues(Expr& lam, const Type* owner, int kind, int ci,
                                                  const std::set<std::string>& guards, const char* what) {
        Expr* v = LambdaValue(lam);
        if (!v) FailAt("OS2131", lam, std::string(what) + " takes one lambda `(f) => value`, the value of each field");
        const std::string name = lam.lambda->params[0].name;
        std::size_t n = kind == 0 ? P.structs[static_cast<std::size_t>(owner->structId)].fields.size()
                                  : P.enums[static_cast<std::size_t>(owner->enumId)].variants[static_cast<std::size_t>(ci)].fields.size();
        std::vector<std::unique_ptr<Expr>> out;
        for (std::size_t i = 0; i < n; ++i) {
            MetaItem it{kind, owner, static_cast<int>(i), ci};
            auto c = CloneExpr(v);
            std::set<std::string> g = guards;
            SubstExpr(c, name, it, g);
            out.push_back(std::move(c));
        }
        return out;
    }
    [[noreturn]] void MetaUse(const Expr& e, const std::string& name, const MetaItem& it) {
        const char* uses = it.kind == 1 ? "c.name, c.index, c.value, c.count, c.Is(v), c.Fields() (with `when foreach`) and "
                                          "c.Make((f) => value)"
                                        : "f.name, f.index, f.Get(value), f.Has(@attribute), f.Argument(@attribute, i), f.HasText(@attribute) and "
                                          "f.TextArgument(@attribute, fallback)";
        FailAt("OS2131", e, "`" + name + "` stands for " + (it.kind == 1 ? "a case" : "a field") +
                                " while compiling, not a value: what it gives is " + uses);
    }
    // The question `f.Has(@a)` / `f.Argument(@a, i)`: the attribute asked for, worked out where the code is.
    const Attribute& MetaAttrArg(Expr& arg) {
        if (arg.kind != ExprKind::AttrRef) FailAt("OS2131", arg, "this question takes an attribute: `@name`");
        ResolveAttribute(*arg.attr, *mod, false);
        return *arg.attr;
    }
    // Replaces the loop name in one copy (an expression).
    void SubstExpr(std::unique_ptr<Expr>& p, const std::string& name, const MetaItem& it, std::set<std::string>& guards) {
        if (!p) return;
        Expr& e = *p;
        if (e.kind == ExprKind::Field && e.kids.size() == 1 && e.kids[0]->kind == ExprKind::Name && e.kids[0]->qual.empty() &&
            e.kids[0]->text == name) {
            if (e.text == "name") p = MetaLiteral(ExprKind::Str, e, MetaName(it));
            else if (e.text == "index") p = MetaNumber(e, it.shown >= 0 ? it.shown : it.index);
            else if (e.text == "count" && it.kind == 1)  // how many values the case carries
                p = MetaNumber(e, static_cast<i128>(P.enums[static_cast<std::size_t>(it.owner->enumId)].variants[static_cast<std::size_t>(it.index)].fields.size()));
            else if (e.text == "value" && it.kind == 1) {
                const EnumInfo& en = P.enums[static_cast<std::size_t>(it.owner->enumId)];
                if (en.type->payload) FailAt("OS2131", e, "`" + name + ".value` is the number of a plain enum's case; " + en.name + " has data");
                p = MetaNumber(e, en.variants[static_cast<std::size_t>(it.index)].value);
            } else MetaUse(e, name, it);
            return;
        }
        if (e.kind == ExprKind::Name && e.qual.empty() && e.text == name) MetaUse(e, name, it);
        if (e.kind == ExprKind::Call && !e.kids.empty() && e.kids[0]->kind == ExprKind::Field &&
            e.kids[0]->kids[0]->kind == ExprKind::Name && e.kids[0]->kids[0]->qual.empty() && e.kids[0]->kids[0]->text == name) {
            const std::string member = e.kids[0]->text;
            const std::size_t nargs = e.kids.size() - 1;
            for (std::size_t i = 1; i < e.kids.size(); ++i) SubstExpr(e.kids[i], name, it, guards);
            if (member == "Get" && it.kind != 1 && nargs == 1) {
                std::unique_ptr<Expr> f = MetaLiteral(ExprKind::Field, e, MetaName(it));
                f->refArg = e.refArg;  // `ref f.Get(v)`: the field is lent to be changed (round E4)
                f->kids.push_back(std::move(e.kids[1]));
                if (it.kind == 0) {
                    f->metaField = true;
                } else {
                    const Expr& v = *f->kids[0];
                    if (v.kind != ExprKind::Name || !v.qual.empty() || !guards.count(v.text))
                        FailAt("OS2131", v, "`" + name + ".Get(v)` reads a value of one case: v must be a parameter tested "
                                            "with `if (c.Is(v))` around this loop");
                    const EnumInfo& en = P.enums[static_cast<std::size_t>(it.owner->enumId)];
                    f->caseField = it.caseIndex;
                    f->made = it.owner;
                    f->fieldOffset = en.variants[static_cast<std::size_t>(it.caseIndex)].fields[static_cast<std::size_t>(it.index)].offset;
                }
                p = std::move(f);
                return;
            }
            if (member == "Has" && nargs == 1) {
                const Attribute& want = MetaAttrArg(*e.kids[1]);
                auto b = MetaLiteral(ExprKind::Bool, e, "");
                b->boolValue = AttrMatches(MetaAttrs(it), want);
                p = std::move(b);
                return;
            }
            if (member == "Argument" && nargs == 2) {
                const Attribute& want = MetaAttrArg(*e.kids[1]);
                Expr& ix = *e.kids[2];
                if (ix.kind != ExprKind::Int) FailAt("OS2131", ix, "the argument's position is a whole number written here (0, 1, ...)");
                const std::size_t k = static_cast<std::size_t>(Eval(ix, i64));
                const Attribute* a = FindAttr(MetaAttrs(it), want.resolved);
                if (!a || k >= a->args.size())
                    FailAt("OS2131", e, "the " + std::string(it.kind == 1 ? "case `" : "field `") + MetaName(it) + "` has no " +
                                            (a ? "argument " + std::to_string(k) + " in its " : "") + "`@" + want.name +
                                            "` (ask with " + name + ".Has(@" + want.name + ") first)");
                if (a->argKinds[k] == 0) p = MetaLiteral(ExprKind::Str, e, a->words[k]);
                else p = CloneExpr(a->args[k].get());
                return;
            }
            if (member == "HasText" && nargs == 1) {  // round E4: whether the attribute has an argument in quotes
                const Attribute& want = MetaAttrArg(*e.kids[1]);
                bool v = false;
                if (const Attribute* a = FindAttr(MetaAttrs(it), want.resolved))
                    for (std::size_t k = 0; k < a->args.size(); ++k) v = v || a->argKinds[k] == 3;
                auto b = MetaLiteral(ExprKind::Bool, e, "");
                b->boolValue = v;
                p = std::move(b);
                return;
            }
            if (member == "TextArgument" && nargs == 2) {  // round E4: the attribute's first argument in quotes, or the fallback
                const Attribute& want = MetaAttrArg(*e.kids[1]);
                if (const Attribute* a = FindAttr(MetaAttrs(it), want.resolved)) {
                    for (std::size_t k = 0; k < a->args.size(); ++k) {
                        if (a->argKinds[k] == 3 && a->args[k]) {
                            p = CloneExpr(a->args[k].get());
                            return;
                        }
                    }
                }
                p = std::move(e.kids[2]);
                return;
            }
            if (it.kind == 1 && member == "Is" && nargs == 1) {
                const EnumInfo& en = P.enums[static_cast<std::size_t>(it.owner->enumId)];
                const VariantInfo& vi = en.variants[static_cast<std::size_t>(it.index)];
                auto t = MetaLiteral(ExprKind::IsType, e, "");
                auto pat = std::make_shared<Pattern>();
                pat->kind = Pattern::Kind::Variant;
                pat->name = vi.name;
                pat->line = e.line;
                pat->col = e.col;
                pat->hasParens = !vi.fields.empty();
                pat->subs.resize(vi.fields.size());
                for (Pattern& sp : pat->subs) {
                    sp.line = e.line;
                    sp.col = e.col;
                }
                t->pattern = std::move(pat);
                t->kids.push_back(std::move(e.kids[1]));
                p = std::move(t);
                return;
            }
            if (it.kind == 1 && member == "Make" && nargs <= 1) {
                const EnumInfo& en = P.enums[static_cast<std::size_t>(it.owner->enumId)];
                const VariantInfo& vi = en.variants[static_cast<std::size_t>(it.index)];
                auto field = MetaLiteral(ExprKind::Field, e, vi.name);
                field->kids.push_back(MetaLiteral(ExprKind::Name, e, "$case"));
                if (vi.fields.empty()) {
                    field->caseMake = it.index;
                    field->made = it.owner;
                    p = std::move(field);
                    return;
                }
                if (nargs == 0) FailAt("OS2131", e, "the case `" + vi.name + "` carries values: c.Make((f) => value) gives each one");
                std::vector<std::unique_ptr<Expr>> vals = MetaValues(*e.kids[1], it.owner, 2, it.index, guards, "c.Make");
                auto call = MetaLiteral(ExprKind::Call, e, "");
                call->kids.push_back(std::move(field));
                for (auto& v : vals) call->kids.push_back(std::move(v));
                call->caseMake = it.index;
                call->made = it.owner;
                p = std::move(call);
                return;
            }
            MetaUse(e, name, it);
        }
        for (auto& k : e.kids) SubstExpr(k, name, it, guards);
        SubstExpr(e.orElse, name, it, guards);
        if (e.lambda && e.lambda->body) SubstStmt(*e.lambda->body, name, it, guards);
        if (e.stmt) SubstStmt(*e.stmt, name, it, guards);
        if (e.pattern) SubstPattern(*e.pattern, name, it, guards);
    }
    void SubstPattern(Pattern& p, const std::string& name, const MetaItem& it, std::set<std::string>& guards) {
        SubstExpr(p.literal, name, it, guards);
        SubstExpr(p.high, name, it, guards);
        for (Pattern& s : p.subs) SubstPattern(s, name, it, guards);
    }
    // The value of a condition made only of what a copy knows (true, false, whole numbers, ! && || and comparisons of
    // them): 1 or 0, or -1 when it depends on values.
    static int MetaKnown(const Expr& e) {
        if (e.kind == ExprKind::Bool) return e.boolValue ? 1 : 0;
        if (e.kind == ExprKind::Unary && e.op == "!") {
            const int v = MetaKnown(*e.kids[0]);
            return v < 0 ? -1 : 1 - v;
        }
        if (e.kind != ExprKind::Binary) return -1;
        if (e.op == "&&" || e.op == "||") {
            const int a = MetaKnown(*e.kids[0]), b = MetaKnown(*e.kids[1]);
            if (e.op == "&&") return a == 0 || b == 0 ? 0 : a < 0 || b < 0 ? -1 : 1;
            return a == 1 || b == 1 ? 1 : a < 0 || b < 0 ? -1 : 0;
        }
        i128 a = 0, b = 0;
        if (!MetaNumberOf(*e.kids[0], a) || !MetaNumberOf(*e.kids[1], b)) return -1;
        const std::string& op = e.op;
        if (op == "==") return a == b;
        if (op == "!=") return a != b;
        if (op == "<") return a < b;
        if (op == "<=") return a <= b;
        if (op == ">") return a > b;
        if (op == ">=") return a >= b;
        return -1;
    }
    static bool MetaNumberOf(const Expr& e, i128& v) {
        if (e.kind == ExprKind::Int) {
            v = 0;
            for (char c : e.text) v = v * 10 + (c - '0');
            return true;
        }
        if (e.kind == ExprKind::Unary && e.op == "-" && MetaNumberOf(*e.kids[0], v)) {
            v = -v;
            return true;
        }
        if (e.kind == ExprKind::Binary && (e.op == "+" || e.op == "-")) {
            i128 a = 0, b = 0;
            if (!MetaNumberOf(*e.kids[0], a) || !MetaNumberOf(*e.kids[1], b)) return false;
            v = e.op == "+" ? a + b : a - b;
            return true;
        }
        return false;
    }
    // The names `cond` tests to hold the loop's case (`c.Is(v)`, alone or joined with &&), before it is replaced.
    static void CaseTests(const Expr& cond, const std::string& name, std::set<std::string>& out) {
        if (cond.kind == ExprKind::Binary && cond.op == "&&") {
            CaseTests(*cond.kids[0], name, out);
            CaseTests(*cond.kids[1], name, out);
        } else if (IsLoopUse(cond, name, "Is", 1) && cond.kids[1]->kind == ExprKind::Name && cond.kids[1]->qual.empty()) {
            out.insert(cond.kids[1]->text);
        }
    }
    void SubstStmt(Stmt& s, const std::string& name, const MetaItem& it, std::set<std::string>& guards) {
        if (s.kind == StmtKind::FieldLoop && s.expr && IsLoopUse(*s.expr, name, "Fields", 0)) {
            if (it.kind != 1) FailAt("OS2131", *s.expr, "`" + name + ".Fields()` walks the values of a case: `" + name + "` is a field");
            s.walkType = it.owner;
            s.walkCase = it.index;
            s.walkGuards.assign(guards.begin(), guards.end());
            s.expr.reset();
        }
        if (s.kind == StmtKind::FieldLoop && s.name == name) {
            if (s.expr) SubstExpr(s.expr, name, it, guards);
            return;  // the inner loop's own name hides this one
        }
        std::set<std::string> inner = guards;
        if (s.kind == StmtKind::If && s.expr && it.kind == 1) CaseTests(*s.expr, name, inner);
        SubstExpr(s.expr, name, it, guards);
        if (s.kind == StmtKind::If && s.expr) {
            // a condition this copy answers (`f.Has(@x)`, `f.index == 0`): only the branch taken stays in the copy, as
            // with `when`, so the other may use what only some fields have (f.Argument(@x, 0))
            const int known = MetaKnown(*s.expr);
            if (known >= 0) {
                std::unique_ptr<Stmt> taken = std::move(known ? s.thenS : s.elseS);
                const int line = s.line, col = s.col;
                if (!taken) {
                    taken = std::make_unique<Stmt>();
                    taken->kind = StmtKind::Block;
                    taken->line = line;
                    taken->col = col;
                }
                s = std::move(*taken);
                SubstStmt(s, name, it, known ? inner : guards);
                return;
            }
        }
        SubstExpr(s.target, name, it, guards);
        SubstExpr(s.choice, name, it, guards);
        for (auto& k : s.body) SubstStmt(*k, name, it, guards);
        if (s.thenS) SubstStmt(*s.thenS, name, it, inner);
        if (s.elseS) SubstStmt(*s.elseS, name, it, guards);
        for (Stmt* k : {s.loop.get(), s.init.get(), s.step.get()})
            if (k) SubstStmt(*k, name, it, guards);
        for (auto& cv : s.caseValues)
            for (auto& v : cv) SubstExpr(v, name, it, guards);
        for (MatchArm& a : s.arms) {
            SubstPattern(a.pattern, name, it, guards);
            SubstExpr(a.guard, name, it, guards);
            if (a.body) SubstStmt(*a.body, name, it, guards);
        }
    }
    // A mistake in one copy: say which field (or case) it was made for. In code okay.core and the library make for a
    // type (Equality's Equals, `==` on an enum), the mistake is the type's: it is shown at the field's declaration.
    [[noreturn]] void MetaMistake(CompileError& err, const MetaItem& it) {
        if (err.code == "OS2132" || err.code == "OS2140") throw err;
        const FuncInfo* o = Outermost();
        const bool library = o && IsLibraryModule(o->module);
        std::string what;
        int line = 0, col = 0;
        std::string module;
        DescribeMeta(it, what, line, col, module);
        if (!library) {
            const std::string was = err.what();
            if (was.find(" (in the copy for ") != std::string::npos) throw err;
            CompileError again(err.code, err.line, err.col, was + " (in the copy for " + what + ")");
            again.file = err.file;
            throw again;
        }
        MetaMistakeLibrary(err, it, what, line, col, module, o);
    }
    // What one copy of a meta loop was made for, and where that is declared: "the field `x` (int) of P", "the case `A` of
    // E", "the value `v` (T) of the case `A` of E".
    void DescribeMeta(const MetaItem& it, std::string& what, int& line, int& col, std::string& module) {
        if (it.kind == 0) {
            const StructInfo& si = P.structs[static_cast<std::size_t>(it.owner->structId)];
            const FieldDecl& fd = si.decl->fields[static_cast<std::size_t>(it.index)];
            what = "the field `" + fd.name + "` (" + si.fields[static_cast<std::size_t>(it.index)].type->name + ") of " + si.name;
            line = fd.line;
            col = fd.col;
            module = si.module;
        } else {
            const EnumInfo& en = P.enums[static_cast<std::size_t>(it.owner->enumId)];
            const int ci = it.kind == 1 ? it.index : it.caseIndex;
            const VariantInfo& vi = en.variants[static_cast<std::size_t>(ci)];
            if (it.kind == 1) {
                what = "the case `" + vi.name + "` of " + en.name;
                line = vi.decl ? vi.decl->line : en.decl->line;
                col = vi.decl ? vi.decl->col : en.decl->col;
            } else {
                const FieldDecl& fd = en.decl->variants[static_cast<std::size_t>(ci)].fields[static_cast<std::size_t>(it.index)];
                what = "the value `" + fd.name + "` (" + vi.fields[static_cast<std::size_t>(it.index)].type->name + ") of the case `" +
                       vi.name + "` of " + en.name;
                line = fd.line;
                col = fd.col;
            }
            module = en.module;
        }
    }
    [[noreturn]] void MetaMistakeLibrary(CompileError& err, const MetaItem& it, const std::string& what, int line, int col,
                                         const std::string& module, const FuncInfo* o) {
        // what the library makes: an interface's default body, or okay.core's helper for `==` (and the others) on an enum
        std::string made = o->defaultOf >= 0 ? P.ifaces[static_cast<std::size_t>(o->defaultOf)].name + "'s `" + o->name + "`"
                                             : "`" + o->display + "`";
        const std::string owner = P.enums.size() && it.kind != 0 ? P.enums[static_cast<std::size_t>(it.owner->enumId)].name : "";
        if (o->defaultOf < 0 && !owner.empty()) {
            const std::string& n = o->name;
            const char* what2 = n == "EnumEquals" ? "`==`" : n == "EnumHash" ? "Hash()" : n == "EnumCompare" ? "Compare"
                                : n == "EnumCopy" ? "Copy()" : n == "EnumText" ? "its text (print, AppendText)" : nullptr;
            if (what2) made = std::string(what2) + " on " + owner;
        }
        CompileError again("OS2132", line, col,
                           made + " is made " + (it.kind == 0 ? "field by field" : "case by case") + ", and " + what +
                               " cannot take part: " + std::string(err.what()) +
                               (it.kind == 0 ? " (give that type the same interface, or write the method by hand)" : ""));
        again.file = ScopeOf(module).file;
        throw again;
    }
    // `when foreach (f in meta.Fields<T>()) { body }`: the statement becomes a block of copies of the body, one per field
    // of T (in declaration order), each checked as written with f's real field type.
    void FieldLoop(Stmt& s) {
        const Type* owner = nullptr;
        int kind = 0, ci = -1;
        std::set<std::string> guards;
        std::size_t n = 0;
        std::vector<std::size_t> seen;  // kind 0: the fields walked (design note 75)
        if (s.walkCase >= 0) {
            owner = s.walkType;
            kind = 2;
            ci = s.walkCase;
            guards.insert(s.walkGuards.begin(), s.walkGuards.end());
            n = P.enums[static_cast<std::size_t>(owner->enumId)].variants[static_cast<std::size_t>(ci)].fields.size();
        } else {
            Expr& w = *s.expr;
            const bool shape = w.kind == ExprKind::Call && w.kids[0]->kind == ExprKind::Field && IsMetaAlias(*w.kids[0]->kids[0]) &&
                               (w.kids[0]->text == "Fields" || w.kids[0]->text == "Cases");
            if (!shape)
                FailAt("OS2131", w, "`when foreach` walks meta.Fields<T>() (a struct's fields) or meta.Cases<E>() (an enum's "
                                    "cases) while compiling");
            Expr& callee = *w.kids[0];
            if (callee.typeArgs.size() != 1)
                Fail("OS2056", callee.line, callee.col, "`meta." + callee.text + "` takes one type argument: meta." + callee.text + "<T>()");
            if (w.kids.size() != 1) Fail("OS2005", callee.line, callee.col, "`meta." + callee.text + "<T>()` takes no arguments");
            owner = Resolve(*callee.typeArgs[0], *mod);
            if (owner->kind == Type::Kind::Param) {  // checked once against its constraints: each instance unrolls it
                s.kind = StmtKind::Block;
                s.body.clear();
                return;
            }
            if (callee.text == "Fields") {
                if (owner->kind != Type::Kind::Struct)
                    Fail("OS2131", callee.line, callee.col, "meta.Fields walks the fields of a struct or class, not " + A(owner->name) +
                                                                (owner->kind == Type::Kind::Enum ? " (an enum's cases: meta.Cases)" : ""));
                if (!owner->isClass) Layout(owner->structId);
                n = P.structs[static_cast<std::size_t>(owner->structId)].fields.size();
                seen = MetaFields(owner->structId);  // design note 75: only the fields visible here
            } else {
                if (owner->kind != Type::Kind::Enum)
                    Fail("OS2131", callee.line, callee.col, "meta.Cases walks the cases of an enum, not " + A(owner->name));
                kind = 1;
                LayoutEnum(owner->enumId);
                n = P.enums[static_cast<std::size_t>(owner->enumId)].variants.size();
            }
        }
        std::vector<std::unique_ptr<Stmt>> copies;
        std::vector<MetaItem> items;
        if (kind != 0 || s.walkCase >= 0) {
            seen.clear();
            for (std::size_t i = 0; i < n; ++i) seen.push_back(i);
        }
        for (std::size_t j = 0; j < seen.size(); ++j) {
            const std::size_t i = seen[j];
            MetaItem it{kind, owner, static_cast<int>(i), ci, kind == 0 && s.walkCase < 0 ? static_cast<int>(j) : -1};
            auto c = CloneStmt(s.loop.get());
            std::set<std::string> g = guards;
            try {
                SubstStmt(*c, s.name, it, g);
            } catch (CompileError& err) {
                MetaMistake(err, it);
            }
            copies.push_back(std::move(c));
            items.push_back(it);
        }
        s.kind = StmtKind::Block;
        s.expr.reset();
        s.loop.reset();
        s.body = std::move(copies);
        ++unrolled_;
        scopes.emplace_back();
        for (std::size_t i = 0; i < s.body.size(); ++i) {
            metaItems_.push_back(items[i]);
            try {
                Statement(*s.body[i]);
            } catch (CompileError& err) {
                metaItems_.pop_back();
                MetaMistake(err, items[i]);
            }
            metaItems_.pop_back();
        }
        scopes.pop_back();
    }

    // okay.meta's calls outside a loop: TypeName<T>(), Count<T>(), Has<T>(@a), Make<T>((f) => value).
    const Type* MetaCall(Expr& e, const std::string& member, Expr& callee) {
        const std::size_t nargs = e.kids.size() - 1;
        if (member == "Fields" || member == "Cases")
            Fail("OS2131", callee.line, callee.col, "meta." + member + "<T>() is walked while compiling: `when foreach (f in meta." + member +
                                                        "<T>()) { ... }`");
        if (member == "Refuse") return MetaRefuse(e, callee);  // round E4
        if (callee.typeArgs.size() != 1)
            Fail("OS2056", callee.line, callee.col, "`meta." + member + "` takes one type argument: meta." + member + "<T>(..)");
        const Type* t = Resolve(*callee.typeArgs[0], *mod);
        const bool param = t->kind == Type::Kind::Param;
        auto need = [&](std::size_t k, const char* shape) {
            if (nargs != k) Fail("OS2005", callee.line, callee.col, std::string("write it ") + shape);
        };
        if (member == "TypeName") {
            need(0, "meta.TypeName<T>()");
            if (param) return strT;
            e = std::move(*MetaLiteral(ExprKind::Str, e, t->name));
            return strT;
        }
        if (member == "Count") {
            need(0, "meta.Count<T>()");
            if (param) return u64;
            std::size_t n = 0;
            if (t->kind == Type::Kind::Struct) n = MetaFields(t->structId).size();  // design note 75: those seen here
            else if (t->kind == Type::Kind::Enum) n = P.enums[static_cast<std::size_t>(t->enumId)].variants.size();
            else Fail("OS2131", callee.line, callee.col, "meta.Count counts a struct's fields or an enum's cases, not " + A(t->name));
            e = std::move(*MetaNumber(e, static_cast<i128>(n)));
            return ConstAt(e, u64);
        }
        if (member == "Has") {
            need(1, "meta.Has<T>(@name)");
            const Attribute& want = MetaAttrArg(*e.kids[1]);
            if (param) return boolT;
            const Attributes* list = nullptr;
            if (t->kind == Type::Kind::Struct) list = &P.structs[static_cast<std::size_t>(t->structId)].decl->attrs;
            else if (t->kind == Type::Kind::Enum) list = &P.enums[static_cast<std::size_t>(t->enumId)].decl->attrs;
            else Fail("OS2131", callee.line, callee.col, "meta.Has asks a struct, class or enum for an attribute, not " + A(t->name));
            const bool v = AttrMatches(*list, want);
            e = std::move(*MetaLiteral(ExprKind::Bool, e, ""));
            e.boolValue = v;
            e.isConst = true;
            e.value = v ? 1 : 0;
            return boolT;
        }
        if (member == "All") {  // every field: `(f) => cond` for each field, joined with && (true for none)
            need(1, "meta.All<T>((f) => condition)");
            if (param) return boolT;
            if (t->kind != Type::Kind::Struct)
                Fail("OS2131", callee.line, callee.col, "meta.All walks the fields of a struct or class, not " + A(t->name));
            if (!t->isClass) Layout(t->structId);
            std::unique_ptr<Expr> chain;
            const std::vector<std::size_t> seen = MetaFields(t->structId);  // design note 75: the fields seen here
            for (std::size_t j = 0; j < seen.size(); ++j) {
                const std::size_t i = seen[j];
                MetaItem it{0, t, static_cast<int>(i), -1, static_cast<int>(j)};
                std::unique_ptr<Expr> c;
                try {
                    Expr* v = LambdaValue(*e.kids[1]);
                    if (!v) FailAt("OS2131", *e.kids[1], "meta.All takes one lambda `(f) => condition`, asked of each field");
                    c = CloneExpr(v);
                    std::set<std::string> g;
                    SubstExpr(c, e.kids[1]->lambda->params[0].name, it, g);
                    const Type* ct = Check(*c, boolT);
                    if (ct != boolT) FailAt("OS2002", *c, "expected bool, found " + ct->name);
                    c->prechecked = true;
                } catch (CompileError& err) {
                    MetaMistake(err, it);
                }
                if (!chain) {
                    chain = std::move(c);
                    continue;
                }
                auto both = MetaLiteral(ExprKind::Binary, e, "");
                both->op = "&&";
                both->kids.push_back(std::move(chain));
                both->kids.push_back(std::move(c));
                chain = std::move(both);
            }
            if (!chain) {
                chain = MetaLiteral(ExprKind::Bool, e, "");
                chain->boolValue = true;
            }
            ++unrolled_;
            e = std::move(*chain);
            if (e.prechecked) {
                e.prechecked = false;
                return e.ty;
            }
            return CheckInner(e, boolT);
        }
        if (member == "Make") {
            need(1, "meta.Make<T>((f) => value)");
            if (param) return t;
            if (t->kind != Type::Kind::Struct)
                Fail("OS2131", callee.line, callee.col, "meta.Make makes a struct or class from its fields, not " + A(t->name) +
                                                            (t->kind == Type::Kind::Enum ? " (a case: c.Make in a meta.Cases loop)" : ""));
            const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
            if (!t->isClass) Layout(t->structId);
            for (std::size_t k = 0; k < si.fields.size(); ++k)  // design note 75: it sets every field
                NeedField(t->structId, k, callee.line, callee.col,
                          "; meta.Make sets every field, so it makes " + si.name + " only where all of them are seen (inside " +
                              si.name + ", or in an interface's default body it lists)");
            std::vector<std::unique_ptr<Expr>> vals;
            for (std::size_t i = 0; i < si.fields.size(); ++i) {
                MetaItem it{0, t, static_cast<int>(i), -1, static_cast<int>(i)};
                try {
                    Expr* v = LambdaValue(*e.kids[1]);
                    if (!v) FailAt("OS2131", *e.kids[1], "meta.Make takes one lambda `(f) => value`, the value of each field");
                    auto c = CloneExpr(v);
                    std::set<std::string> g;
                    SubstExpr(c, e.kids[1]->lambda->params[0].name, it, g);
                    vals.push_back(std::move(c));
                } catch (CompileError& err) {
                    MetaMistake(err, it);
                }
            }
            Expr lit;
            lit.kind = ExprKind::StructLit;
            lit.line = e.line;
            lit.col = e.col;
            lit.text = si.name;
            for (std::size_t i = 0; i < si.fields.size(); ++i) {
                lit.fieldNames.push_back(si.fields[i].name);
                lit.fieldLines.push_back(e.line);
                lit.fieldCols.push_back(e.col);
                lit.kids.push_back(std::move(vals[i]));
            }
            e = std::move(lit);
            for (std::size_t i = 0; i < si.fields.size(); ++i) {
                MetaItem it{0, t, static_cast<int>(i), -1};
                const FieldInfo& f = si.fields[i];
                try {
                    Require(*e.kids[i], Check(*e.kids[i], f.type), f.type);
                    Consume(*e.kids[i], true);
                } catch (CompileError& err) {
                    MetaMistake(err, it);
                }
            }
            if (si.isClass) MakesObject(si.type);
            return si.type;
        }
        Fail("OS2001", callee.line, callee.col, "`meta." + member + "` is not in okay.meta (it has Fields, Cases, Make, All, "
                                                "TypeName, Count, Has and Refuse)");
    }
    // round E4: meta.Refuse("why"): a mistake (OS2140) where the code that holds it is kept, so a library's generic code
    // can say which types it does not take. In a block a `when T == ...` drops for the type, it is never seen.
    const Type* MetaRefuse(Expr& e, Expr& callee) {
        if (!callee.typeArgs.empty() || e.kids.size() != 2 || e.kids[1]->kind != ExprKind::Str)
            Fail("OS2005", callee.line, callee.col, "write it meta.Refuse(\"why\"), the reason written in quotes");
        // shown at the field the copy was made for, when the refusal is reached from one (the library's generic code
        // called from a default body: the program's field is what has to change, not the library)
        std::string what, module;
        int line = 0, col = 0, file = -1;
        if (!metaItems_.empty()) {
            DescribeMeta(metaItems_.back(), what, line, col, module);
            file = ScopeOf(module).file;
        } else if (const FuncInfo* o = Outermost(); o && !o->originText.empty()) {
            what = o->originText;
            line = o->originLine;
            col = o->originCol;
            file = o->originFile;
        }
        if (what.empty()) Fail("OS2140", callee.line, callee.col, e.kids[1]->text);
        CompileError err("OS2140", line, col, e.kids[1]->text + " (in the copy for " + what + ")");
        err.file = file;
        throw err;
    }
    // `f.Get(v)` over the values of a case: the value of that case in v (the loop's `if (c.Is(v))` made sure it is one).
    const Type* CaseFieldRead(Expr& e) {
        Expr& base = *e.kids[0];
        const Type* bt = Check(base, nullptr);
        Consume(base, false);
        if (bt != e.made) FailAt("OS2131", base, "expected " + e.made->name + ", found " + bt->name);
        const int v = base.kind == ExprKind::Name ? base.var : -1;
        if (v < 0 || !fn->vars[static_cast<std::size_t>(v)].isParam || fn->vars[static_cast<std::size_t>(v)].mode != ParamMode::Read)
            FailAt("OS2131", base, "`f.Get(v)` reads a value of one case: v must be a parameter that is only read (so it keeps "
                                   "the case `c.Is(v)` found)");
        const EnumInfo& en = P.enums[static_cast<std::size_t>(bt->enumId)];
        const VariantInfo& vi = en.variants[static_cast<std::size_t>(e.caseField)];
        for (const FieldInfo& f : vi.fields)
            if (f.name == e.text) return f.type;
        Fail("OS2010", e.line, e.col, vi.name + " has no value `" + e.text + "`");
    }
    // `c.Make(..)` of a meta.Cases loop: the case, made as `E.Case(values)` would be.
    const Type* CaseMake(Expr& e) {
        EnumInfo& en = P.enums[static_cast<std::size_t>(e.made->enumId)];
        const int call = e.kind == ExprKind::Call ? 1 : 0;
        e.caseMake = -1;
        return EnumCase(e, en, nullptr, call);
    }

    // `struct V : math.Fieldwise<T>` (round E3, X4): the maths is made field by field, so every field is one T, a number.
    void FieldwiseFields(const StructInfo& si, const Type* t, const TypeRef& at) {
        if (!t->IsInt() && !t->IsFloat())
            Fail("OS2133", at.line, at.col, "math.Fieldwise<" + t->name + ">: the fields' type is a number type (int, long, "
                                            "float, double ...), not " + A(t->name));
        if (si.fields.empty()) Fail("OS2133", at.line, at.col, si.name + " has no fields for math.Fieldwise to work on");
        for (std::size_t i = 0; i < si.fields.size(); ++i)
            if (si.fields[i].type != t)
                Fail("OS2133", si.decl->fields[i].line, si.decl->fields[i].col,
                     "the field `" + si.fields[i].name + "` of " + si.name + " is " + A(si.fields[i].type->name) +
                         ": math.Fieldwise<" + t->name + "> works on structs whose fields are all " + t->name);
    }

    // -- what every value has (round E3): the methods of okay.core's Equality, Hashing, Ordered, Copying and Text on the
    // built-in types, arrays and enums, so a field of any of them can take part in what a struct lists.

    // A call of okay.core's function `name` with `args` (already checked values keep their annotations) in place of e.
    const Type* CoreCall(Expr& e, const char* name, std::vector<std::unique_ptr<Expr>> args, const char* module = "okay.core") {
        auto callee = std::make_unique<Expr>();
        callee->kind = ExprKind::Name;
        callee->text = name;
        callee->qual = module;
        callee->line = e.line;
        callee->col = e.col;
        Expr call;
        call.kind = ExprKind::Call;
        call.line = e.line;
        call.col = e.col;
        call.kids.push_back(std::move(callee));
        for (auto& a : args) call.kids.push_back(std::move(a));
        e = std::move(call);
        return Call(e);
    }
    // ---- the view rule (round E5, design note 69; owner default 9 of the expressiveness plan): a string_view taken
    // from a string cannot outlive the string or be used after it changes. Each variable that can hold a view keeps
    // the roots it may look into (VarInfo::viewRoots); changing, moving or lending a root with `ref` makes those
    // variables unusable until they are set again (StaleViews, the same flow as moves); a view is kept only where its
    // roots live at least as long (KeepView); a function returns only views of what its caller gave it (ReturnView).
    // Conservative: a call that returns a view is taken to look into every string and view it was given.
    std::map<const Type*, char> seesText_, ownsText_;
    // Whether a value of type t can hold a string_view (a view, or a struct, enum, array, List.. holding one; a
    // function value, which may have captured one; an interface value, which may box one).
    bool SeesText(const Type* t, int depth = 0) {
        if (!t || depth > 16) return false;
        auto f = seesText_.find(t);
        if (f != seesText_.end()) return f->second != 0;
        bool r = false;
        switch (t->kind) {
        case Type::Kind::Str:
        case Type::Kind::Func:
        case Type::Kind::Iface: r = true; break;
        case Type::Kind::Slice: r = true; break;  // round E6 (X22): a slice is a view of items it does not own
        case Type::Kind::Array:
        case Type::Kind::Ptr: r = SeesText(t->elem, depth + 1); break;
        case Type::Kind::Struct:
            if (!t->isClass)
                for (const FieldInfo& fi : P.structs[static_cast<std::size_t>(t->structId)].fields)
                    if (SeesText(fi.type, depth + 1)) r = true;
            break;
        case Type::Kind::Enum:
            for (const VariantInfo& v : P.enums[static_cast<std::size_t>(t->enumId)].variants)
                for (const FieldInfo& fi : v.fields)
                    if (SeesText(fi.type, depth + 1)) r = true;
            break;
        default: break;
        }
        if (depth == 0) seesText_[t] = r;
        return r;
    }
    // Whether a value of type t owns text bytes a view could be taken of (a string, or a struct, array, List.. of them).
    bool OwnsText(const Type* t, int depth = 0) {
        if (!t || depth > 16) return false;
        if (IsTextString(t)) return true;
        auto f = ownsText_.find(t);
        if (f != ownsText_.end()) return f->second != 0;
        bool r = false;
        switch (t->kind) {
        case Type::Kind::Array:
        case Type::Kind::Ptr: r = OwnsText(t->elem, depth + 1); break;
        case Type::Kind::Struct:
            if (t->isClass) {
                r = true;  // an object may hold strings: a view into it is a view of shared memory
                break;
            }
            for (const FieldInfo& fi : P.structs[static_cast<std::size_t>(t->structId)].fields)
                if (OwnsText(fi.type, depth + 1)) r = true;
            break;
        case Type::Kind::Enum:
            for (const VariantInfo& v : P.enums[static_cast<std::size_t>(t->enumId)].variants)
                for (const FieldInfo& fi : v.fields)
                    if (OwnsText(fi.type, depth + 1)) r = true;
            break;
        case Type::Kind::Iface: r = true; break;
        default: break;
        }
        if (depth == 0) ownsText_[t] = r;
        return r;
    }
    static void AddRoot(std::vector<int>& out, int r) {
        if (std::find(out.begin(), out.end(), r) == out.end()) out.push_back(r);
    }
    // A variable whose value comes from outside this function: a parameter (the caller's), or a lambda's capture.
    bool Outside(int v) const {
        if (v < 0) return false;
        const VarInfo& vi = fn->vars[static_cast<std::size_t>(v)];
        if (vi.ownCopy) return true;
        if (std::find(fn->capVars.begin(), fn->capVars.end(), v) != fn->capVars.end()) return true;
        return vi.isParam;
    }
    // Whether returning a view rooted at v is allowed: a parameter not given with `own` (an own string ends here), or
    // a view parameter, or a capture.
    bool OutsideForReturn(int v) const {
        if (!Outside(v)) return false;
        const VarInfo& vi = fn->vars[static_cast<std::size_t>(v)];
        return !(vi.isParam && vi.mode == ParamMode::Own && !const_cast<Checker*>(this)->SeesText(vi.type));
    }
    // The owners of the bytes a view of the string (or string-holding value) `e` would look into.
    void PlaceRoots(const Expr& e, std::vector<int>& out) {
        switch (e.kind) {
        case ExprKind::Name:
            if (e.var >= 0 && e.global < 0) {
                AddRoot(out, e.var);
                const VarInfo& vi = fn->vars[static_cast<std::size_t>(e.var)];
                if (vi.isRef && vi.lentFrom >= 0) AddRoot(out, vi.lentFrom);  // a `match` name inside that variable
                for (int r : vi.viewRoots) AddRoot(out, r);  // a `ref` view-holder's own roots
            }
            return;
        case ExprKind::Field:
            if (e.kids.empty() || !e.kids[0]) return;
            if (e.kids[0]->ty && e.kids[0]->ty->isClass) {  // inside a class object: shared memory
                AddRoot(out, kRootShared);
                PlaceRoots(*e.kids[0], out);
                return;
            }
            PlaceRoots(*e.kids[0], out);
            return;
        case ExprKind::Index:
            if (e.kids[0]->ty && e.kids[0]->ty->kind == Type::Kind::Array) PlaceRoots(*e.kids[0], out);
            return;
        case ExprKind::Cast: PlaceRoots(*e.kids[0], out); return;
        case ExprKind::Unary: return;  // `*p`: unsafe code's own memory
        case ExprKind::Call:
            if (e.refPlace) {  // a `ref` result: a place inside what the call was given
                CallArgRoots(e, out, true);
                return;
            }
            AddRoot(out, kRootTemp);
            return;
        default:
            if (IsTemporary(e) || e.kind == ExprKind::Interp) AddRoot(out, kRootTemp);
            return;
        }
    }
    // What a call's result may look into: every string it was lent (not given with `own`), the roots of every view it
    // was given, and shared memory when it was given a class object.
    void CallArgRoots(const Expr& e, std::vector<int>& out, bool placesOnly = false) {
        const bool sliceOut = e.ty && HoldsSlice(e.ty);  // round E6 (X22): a slice result looks into items
        if (!placesOnly && (e.builtin == kCallValue || e.builtin == kCallCValue))  // a function value: what it captured
            ViewRoots(*e.kids[0], out);
        const std::vector<const Expr*> args = CallArgsWithReceiver(e);
        const FuncInfo* g = e.callee >= 0 && e.builtin == kNoBuiltin ? &P.funcs[static_cast<std::size_t>(e.callee)] : nullptr;
        // a constructor call `T(args)`: its args are the Init method's parameters after `this`
        const std::size_t shift = g && g->methodOf >= 0 && e.kids[0]->kind != ExprKind::Field ? 1 : 0;
        for (std::size_t i = 0; i < args.size(); ++i) {
            const Expr& a = *args[i];
            if (!a.ty) continue;
            // the parameter's mode (`this` is parameter 0 of a method, as it is args[0] here); an enum case's values
            // are given to it
            const std::size_t p = i + shift;
            const bool own = a.ownArg || e.builtin == kEnumMake || (g && p < g->modes.size() && g->modes[p] == ParamMode::Own);
            const bool object = a.ty->isClass || a.ty->kind == Type::Kind::Iface;
            if (object && e.ty && (e.ty->isClass || e.ty->kind == Type::Kind::Iface || e.ty->kind == Type::Kind::Func ||
                                   !ViewsInsideFields(e.ty)))
                continue;  // an object in, an object out (`Shape t = Bigger(c)`): a reference, not a view of its text
            if (!placesOnly && SeesText(a.ty)) ViewRoots(a, out);
            if (!own && (OwnsText(a.ty) || (sliceOut && OwnsItems(a.ty)))) {
                if (object) AddRoot(out, kRootShared);
                PlaceRoots(a, out);
            }
        }
    }
    // Whether a value of type t can hold a view (a string_view, a slice, an interface value) other than through a
    // function value kept in a field, which is always an owning lambda (its captures are copies and counted
    // references; a lambda that borrows is a local only): a struct of plain values and function fields made from a
    // class object (`Routes(site) -> Router`) holds the object, not a view of its text (design note 211).
    bool ViewsInsideFields(const Type* t, int depth = 0) {
        if (!t || depth > 16) return false;
        if (t->kind == Type::Kind::Func) return depth == 0;
        if (t->kind == Type::Kind::Struct && !t->isClass) {
            for (const FieldInfo& fi : P.structs[static_cast<std::size_t>(t->structId)].fields)
                if (ViewsInsideFields(fi.type, depth + 1)) return true;
            return false;
        }
        if (t->kind == Type::Kind::Array || t->kind == Type::Kind::Ptr) return ViewsInsideFields(t->elem, depth + 1);
        if (t->kind == Type::Kind::Enum) {
            for (const VariantInfo& v : P.enums[static_cast<std::size_t>(t->enumId)].variants)
                for (const FieldInfo& fi : v.fields)
                    if (ViewsInsideFields(fi.type, depth + 1)) return true;
            return false;
        }
        return t->kind == Type::Kind::Str || t->kind == Type::Kind::Iface || t->kind == Type::Kind::Slice;
    }
    // Round E6 (X22): whether a value of type t holds a slice (a view of items); and whether it owns items a slice
    // could look into (an array, a List or Map, a pointer's memory, or a struct holding one).
    bool HoldsSlice(const Type* t, int depth = 0) const {
        if (!t || depth > 16) return false;
        if (t->kind == Type::Kind::Slice) return true;
        if (t->kind == Type::Kind::Array) return HoldsSlice(t->elem, depth + 1);
        if (t->kind == Type::Kind::Struct && !t->isClass)
            for (const FieldInfo& f : P.structs[static_cast<std::size_t>(t->structId)].fields)
                if (HoldsSlice(f.type, depth + 1)) return true;
        if (t->kind == Type::Kind::Enum)
            for (const VariantInfo& v : P.enums[static_cast<std::size_t>(t->enumId)].variants)
                for (const FieldInfo& f : v.fields)
                    if (HoldsSlice(f.type, depth + 1)) return true;
        return false;
    }
    bool OwnsItems(const Type* t, int depth = 0) const {
        if (!t || depth > 16) return false;
        if (t->kind == Type::Kind::Array || t->kind == Type::Kind::Ptr || t->isClass) return true;
        if (t->kind == Type::Kind::Struct)
            for (const FieldInfo& f : P.structs[static_cast<std::size_t>(t->structId)].fields)
                if (OwnsItems(f.type, depth + 1)) return true;
        return false;
    }
    // Whether the bytes of the variable v can move or end while v lives (a string, a List, a Map, a pointer's memory,
    // an object): then a change of v ends the views of it. An array's own items stay where they are (round E6).
    bool BytesMove(int v) {
        if (v < 0 || !fn || static_cast<std::size_t>(v) >= fn->vars.size()) return true;
        const Type* t = fn->vars[static_cast<std::size_t>(v)].type;
        return OwnsText(t) || MovesItems(t);
    }
    bool MovesItems(const Type* t, int depth = 0) const {
        if (!t || depth > 16) return false;
        if (t->kind == Type::Kind::Ptr || t->isClass || t->kind == Type::Kind::Iface || t->kind == Type::Kind::Param) return true;
        if (t->kind == Type::Kind::Array) return MovesItems(t->elem, depth + 1);
        if (t->kind == Type::Kind::Struct)
            for (const FieldInfo& f : P.structs[static_cast<std::size_t>(t->structId)].fields)
                if (MovesItems(f.type, depth + 1)) return true;
        if (t->kind == Type::Kind::Enum)
            for (const VariantInfo& vi : P.enums[static_cast<std::size_t>(t->enumId)].variants)
                for (const FieldInfo& f : vi.fields)
                    if (MovesItems(f.type, depth + 1)) return true;
        return false;
    }
    // What the value `e` (of a type that can hold a view) may look into.
    void ViewRoots(const Expr& e, std::vector<int>& out) {
        if (!e.ty) return;
        if (e.toSlice) {  // round E6 (X22): an array used as a slice looks into the array
            if (e.kind == ExprKind::ArrayLit || (IsTemporary(e) && !NeedsCleanup(e.ty))) AddRoot(out, kRootFrame);
            else PlaceRoots(e, out);
            return;
        }
        switch (e.kind) {
        case ExprKind::Name:
            if (e.var >= 0 && e.global < 0 && SeesText(e.ty)) {
                const VarInfo& vi = fn->vars[static_cast<std::size_t>(e.var)];
                if (Outside(e.var)) AddRoot(out, kRootCaller);
                for (int r : vi.viewRoots) AddRoot(out, r);
                if (vi.isRef && vi.lentFrom >= 0) {  // a `match` name inside a variable: that variable's views
                    for (int r : fn->vars[static_cast<std::size_t>(vi.lentFrom)].viewRoots) AddRoot(out, r);
                    if (Outside(vi.lentFrom)) AddRoot(out, kRootCaller);
                }
            }
            return;
        case ExprKind::Field:
        case ExprKind::Index:
            if (!SeesText(e.ty) || e.kids.empty() || !e.kids[0]) return;
            if (e.kids[0]->ty && e.kids[0]->ty->isClass) return;  // a class object holds only views of static text
            ViewRoots(*e.kids[0], out);
            return;
        case ExprKind::Slice:
            if (e.kids[0]->ty && (e.kids[0]->ty->kind == Type::Kind::Str || e.kids[0]->ty->kind == Type::Kind::Slice))
                ViewRoots(*e.kids[0], out);
            else if (e.kids[0]->ty && e.kids[0]->ty->kind == Type::Kind::Array)  // round E6: a slice of an array
                PlaceRoots(*e.kids[0], out);
            return;
        case ExprKind::Cast:
            ViewRoots(*e.kids[0], out);
            return;
        case ExprKind::IfExpr:
        case ExprKind::MatchExpr:
        case ExprKind::Coalesce:
        case ExprKind::With:
        case ExprKind::StructLit:
        case ExprKind::ArrayLit:
        case ExprKind::Lambda:
            for (const auto& k : e.kids)
                if (k) ViewRoots(*k, out);
            if (e.orElse) ViewRoots(*e.orElse, out);
            return;
        case ExprKind::Call:
            if (!SeesText(e.ty) && !e.refPlace) return;
            CallArgRoots(e, out);
            if (e.orElse) ViewRoots(*e.orElse, out);
            return;
        case ExprKind::Query:  // round E6: what its hidden variable was set to look into
            if (e.var >= 0)
                for (int r : fn->vars[static_cast<std::size_t>(e.var)].viewRoots) AddRoot(out, r);
            return;
        default:
            return;
        }
    }
    std::string RootNames(const std::vector<int>& roots) const {
        std::string names;
        for (int r : roots) {
            std::string n = r == kRootTemp     ? "a new string"
                            : r == kRootShared ? "a string inside a class object"
                            : r == kRootCaller ? "the caller's text"
                            : r == kRootFrame  ? "an array made here"
                                               : "`" + fn->vars[static_cast<std::size_t>(r)].name + "`";
            if (r >= 0 && fn->vars[static_cast<std::size_t>(r)].name.compare(0, 1, "$") == 0) continue;  // a hidden one
            names += (names.empty() ? "" : ", ") + n;
        }
        return names.empty() ? "a string" : names;
    }
    static std::string PlaceText(const Expr& e) {
        if (e.kind == ExprKind::Name) return e.text;
        if (e.kind == ExprKind::Field && !e.kids.empty() && e.kids[0]) return PlaceText(*e.kids[0]) + "." + e.text;
        if (e.kind == ExprKind::Index && !e.kids.empty() && e.kids[0]) return PlaceText(*e.kids[0]) + "[..]";
        return "..";
    }
    // The local variable a place is inside (-1: a module variable; -2: memory unsafe code reaches through a pointer,
    // which the rule leaves to that code, as a List's items); `shared`: it is reached through a class object.
    int TargetRoot(const Expr& target, bool& shared) {
        const Expr* t = &target;
        shared = false;
        while (t) {
            if (t->kind == ExprKind::Name) return t->global >= 0 ? -1 : t->var;
            if (t->kind == ExprKind::Unary) return -2;  // `*p = v`: unsafe code's own memory
            if (t->kind == ExprKind::Field || t->kind == ExprKind::Index) {
                if (t->kids.empty() || !t->kids[0]) return -1;
                if (t->kids[0]->ty && t->kids[0]->ty->isClass) shared = true;
                if (t->kids[0]->ty && t->kids[0]->ty->kind == Type::Kind::Ptr) return -2;  // `p[i] = v`, `p.f = v` (unsafe)
                t = t->kids[0].get();
                continue;
            }
            if (t->kind == ExprKind::Call && t->refPlace) {  // `list.At(i) = v`: inside the receiver
                if (t->kids[0]->kind == ExprKind::Field && !t->kids[0]->kids.empty()) {
                    t = t->kids[0]->kids[0].get();
                    continue;
                }
                return -1;
            }
            return -1;
        }
        return -1;
    }
    // A value that looks into `roots` is kept in the place rooted at `target` (a local variable or parameter; -1 a
    // module variable or other memory; `shared`: inside a class object).
    void KeepView(const std::vector<int>& roots, int target, bool shared, const Expr& at, const std::string& what) {
        if (roots.empty() || !fn) return;
        const bool sl = at.ty && HoldsSlice(at.ty) && !(at.ty == strT);  // round E6: a slice's words
        const std::string news = sl ? "a new List or array" : "a new string";
        const std::string keep = sl ? "keep the items in a List of its own (`.ToList()`) instead" : "keep a copy of the text (string(..)) instead";
        if (target == -2 || (target >= 0 && Outside(target)))  // the caller's place: this function keeps what it gave
            for (int r : roots)
                if (r == kRootCaller || (r >= 0 && r != target && Outside(r))) fn->keepsViews = true;
        if (target == -2) return;
        for (int r : roots)
            if (r == kRootTemp)
                FailAt("OS2156", at, what + " would keep a view of " + news + " that ends with this statement: keep " +
                                       (sl ? std::string("it in a variable first, or a List of the items (`.ToList()`)")
                                           : std::string("the string in a variable first, or a copy of the text (string(..))")));
        for (int r : roots)
            if (r == kRootShared)
                FailAt("OS2156", at, what + " would keep a view of " + (sl ? std::string("a List or array") : std::string("a string")) +
                                       " inside a class object, which any holder of the object can change: " + keep);
        if (target < 0 || shared)
            FailAt("OS2156", at, what + " would keep a view of " + RootNames(roots) + " in " +
                                     (shared ? "a class object" : "a module variable") +
                                     ", which can outlive it: " + keep);
        VarInfo& tv = fn->vars[static_cast<std::size_t>(target)];
        for (int r : roots) {
            if (r >= 0 && r != target && Outside(target)) {
                const VarInfo& rv = fn->vars[static_cast<std::size_t>(r)];
                if (rv.isParam && rv.mode == ParamMode::Ref && !SeesText(rv.type))  // a call lends it to be filled
                    FailAt("OS2156", at, what + " would keep a view of `" + rv.name + "`, a `ref` parameter its caller "
                                           "goes on changing: " + keep);
            }
            if (r == kRootFrame) {  // round E6: lives as long as this function
                if (Outside(target))
                    FailAt("OS2156", at, what + " belongs to this function's caller and would keep a view of an array made "
                                           "here, which ends with this function: " + keep);
                continue;
            }
            if (r == target || r == kRootCaller || OutsideForReturn(r)) continue;
            const VarInfo& rv = fn->vars[static_cast<std::size_t>(r)];
            if (Outside(target))
                FailAt("OS2156", at, what + " belongs to this function's caller and would keep a view of `" + rv.name +
                                       "`, which ends with this function: " + keep);
            if (rv.depth > tv.depth)
                FailAt("OS2156", at, what + " lives longer than `" + rv.name + "` (declared in a block inside), so it would "
                                       "keep a view of it after it ends: " + keep);
        }
        for (int r : roots)
            if (r != target) AddRoot(tv.viewRoots, r);
    }
    // `return v` of a value that can hold a view: only views of what the caller gave (parameters, captures). `throw v`
    // too (design note 194: `throw r.Fail($"..")` threw an error whose `string_view` looked into a string that had
    // ended, and the message printed garbage): a new string ends with the statement even when a `try` of this function
    // catches it (`local`), and when it leaves the function the rules of `return` hold.
    void ReturnView(const Expr& e, bool isThrow = false, bool local = false) {
        std::vector<int> roots;
        ViewRoots(e, roots);
        const bool sl = e.ty && HoldsSlice(e.ty);  // round E6: a slice's words
        const std::string does = isThrow ? "this throws an error holding a view of " : "this returns a view of ";
        const std::string give = isThrow ? "give the error a string (string(..)) instead" : "return a string (string(..)) instead";
        for (int r : roots) {
            if (r == kRootShared || r == kRootCaller) continue;  // the caller's (an object it gave is shared there)
            if (r == kRootTemp)
                FailAt("OS2157", e, sl ? does + "a new List or array that ends with this statement: " +
                                             (isThrow ? "give it a List (`.ToList()`) instead" : "return a List (`.ToList()`) instead")
                                       : does + "a new string that ends with this statement: " + give);
            if (local) continue;  // caught in this function: its variables are still there
            if (r == kRootFrame)
                FailAt("OS2157", e, does + "an array made here, which ends with this function: " +
                                        (isThrow ? "give it a List (`.ToList()`) instead" : "return a List (`.ToList()`) instead"));
            if (isThrow && !OutsideForReturn(r)) {
                // a thrown error: refused when it looks into a string or list variable of this function itself; a
                // struct or an enum variable a call was given (`r.Fail("..")`) is passed, as the call's result may
                // only be said to look into it (no per-function summary yet, design note 194)
                const Type* vt = fn->vars[static_cast<std::size_t>(r)].type;
                if (vt && !IsTextString(vt) && (vt->kind == Type::Kind::Struct || vt->kind == Type::Kind::Enum) && !vt->isClass) continue;
            }
            if (!OutsideForReturn(r))
                FailAt("OS2157", e, does + "`" + fn->vars[static_cast<std::size_t>(r)].name + "`, which ends "
                                    "with this function: " + (sl ? std::string(isThrow ? "give it a List (`.ToList()`) instead" : "return a List (`.ToList()`) instead") + ", or take the items as a parameter"
                                                                 : give + ", or take the text as a parameter"));
        }
    }
    // v changed, moved or was lent with `ref`: the variables that look into it cannot be read until they are set again.
    void StaleViews(int v, int line, int col) {
        if (v < 0 || !fn) return;
        if (!BytesMove(v)) return;  // round E6: an array's items stay where they are when it changes
        for (std::size_t i = 0; i < fn->vars.size(); ++i) {
            const auto& r = fn->vars[i].viewRoots;
            if (static_cast<int>(i) != v && std::find(r.begin(), r.end(), v) != r.end()) MarkMoved(static_cast<int>(i), line, col);
        }
    }
    // The variables holding views that a loop reads (in its condition or body): one that is unusable at the end of a
    // round would be read unusable in the next.
    std::vector<std::set<int>> viewLoops_;
    // Design note 101: the names that point into another variable (`ref` locals, pattern names) read in each loop being
    // checked; LoopMoves lets one that the loop never reads be ended in it (nothing in the next round uses it).
    std::vector<std::set<int>> pointerLoopReads_;
    struct ViewLoop {
        Checker& c;
        explicit ViewLoop(Checker& ch) : c(ch) {
            c.viewLoops_.emplace_back();
            c.pointerLoopReads_.emplace_back();
        }
        ~ViewLoop() {
            c.viewLoops_.pop_back();
            c.pointerLoopReads_.pop_back();
        }
    };
    void ViewLoopEnd(const Flow& before, const Flow& end, std::size_t outer, const Stmt& s) {
        if (end.dead || viewLoops_.empty()) return;
        for (int v : viewLoops_.back()) {
            std::size_t i = static_cast<std::size_t>(v);
            if (i >= outer || i >= end.moved.size() || !end.moved[i].first) continue;
            if (i < before.moved.size() && before.moved[i].first) continue;
            const VarInfo& vi = fn->vars[i];
            const bool walk = vi.name.compare(0, 5, "$each") == 0 || vi.name.compare(0, 5, "$walk") == 0;
            Fail("OS2155", end.moved[i].first, end.moved[i].second,
                 walk ? "this changes " + RootNames(vi.viewRoots) + " while the `foreach` on line " + std::to_string(s.line) +
                            " walks a view of it (its bytes may move): change a copy, or collect the changes and make them "
                            "after the loop"
                      : "this changes " + RootNames(vi.viewRoots) + " inside the loop, and `" + vi.name + "` looks into it and "
                            "is read in the loop: the next round would read it after the change (take the view again "
                            "inside the loop)");
        }
    }
    // A call (round E5, the view rule): what it is lent to change cannot be looked into by its other arguments; a place
    // it is lent with `ref` may keep the views the others give it; what borrowing lambdas it is given capture may
    // change; a function value given away with `own` cannot take views with it.
    void ViewCallCheck(Expr& call, const FuncInfo& g, std::size_t first, bool knownBody = true) {
        if (first == 1 && IsMutexLock(g)) MutexLockCheck(call);  // UH-2
        if (first == 1) AtomicOrderCheck(call, g);
        if (!fn) return;
        auto mode = [&](std::size_t k) {  // the mode of parameter k (0: the first argument after the receiver)
            std::size_t p = first + k;
            return p < g.modes.size() ? g.modes[p] : ParamMode::Read;
        };
        struct Arg {
            Expr* e;
            bool ref;
            bool own;
        };
        std::vector<Arg> args;
        if (call.kids[0]->kind == ExprKind::Field && call.thisMode >= 0 && !call.kids[0]->kids.empty())
            args.push_back({call.kids[0]->kids[0].get(), call.thisMode == static_cast<int>(ParamMode::Ref),
                            call.thisMode == static_cast<int>(ParamMode::Own)});
        for (std::size_t i = 1; i < call.kids.size(); ++i)
            args.push_back({call.kids[i].get(), call.kids[i]->refArg || mode(i - 1) == ParamMode::Ref,
                            call.kids[i]->ownArg || mode(i - 1) == ParamMode::Own});
        std::vector<std::vector<int>> roots(args.size());
        for (std::size_t i = 0; i < args.size(); ++i) {
            Expr& a = *args[i].e;
            if (!a.ty) continue;
            if (SeesText(a.ty)) ViewRoots(a, roots[i]);
            if (args[i].own && a.ty->kind == Type::Kind::Func && !roots[i].empty())
                FailAt("OS2158", a, "this function value looks into " + RootNames(roots[i]) + " and is given away (`own`): "
                                    "it could run after that changed; capture a copy of the text (string(..)) instead");
        }
        for (std::size_t i = 0; i < args.size(); ++i) {
            Expr& a = *args[i].e;
            std::vector<int> changed;  // what this argument lets the call change
            if (args[i].ref) {
                bool shared = false;
                int r = TargetRoot(a, shared);
                if (r >= 0) changed.push_back(r);
            }
            if (a.kind == ExprKind::Lambda && a.borrowing)
                for (const auto& k : a.kids)
                    if (k && k->var >= 0) changed.push_back(k->var);
            if (a.kind == ExprKind::Name && a.var >= 0)
                for (int c : fn->vars[static_cast<std::size_t>(a.var)].closureCaps) changed.push_back(c);
            for (int c : changed)
                for (std::size_t j = 0; j < args.size(); ++j)
                    if (j != i && BytesMove(c) && std::find(roots[j].begin(), roots[j].end(), c) != roots[j].end() &&
                        !(args[i].ref && ViewApart(*args[j].e, a, c)))
                        FailAt("OS2155", *args[j].e, "this view looks into `" + fn->vars[static_cast<std::size_t>(c)].name +
                                                         "`, which the same call may change (its bytes may move): copy the "
                                                         "text first (string(..))");
            const bool mayKeep = !(knownBody && g.viewsChecked && !g.keepsViews);  // its body says whether it keeps any
            if (args[i].ref && a.ty && SeesText(a.ty) && mayKeep) {  // a place lent with `ref` may keep what the others look into
                std::vector<int> given;
                for (std::size_t j = 0; j < args.size(); ++j) {
                    if (j == i || !args[j].e->ty) continue;
                    for (int r : roots[j]) AddRoot(given, r);
                    if (!args[j].own && !args[j].ref && OwnsText(args[j].e->ty)) {  // lent to read: may be kept
                        if (args[j].e->ty->isClass || args[j].e->ty->kind == Type::Kind::Iface) AddRoot(given, kRootShared);
                        PlaceRoots(*args[j].e, given);
                    }
                }
                given.erase(std::remove(given.begin(), given.end(), kRootShared), given.end());  // only read in the call
                bool shared = false;
                int r = TargetRoot(a, shared);
                std::vector<int> keep;
                for (int g : given)
                    if (g != r) keep.push_back(g);
                if (!keep.empty() && r >= 0 && !shared) KeepView(keep, r, shared, *args[i].e, "`" + PlaceText(a) + "`");
            }
            for (int c : changed)
                if (!args[i].ref) StaleViews(c, call.line, call.col);  // a borrowing lambda may have changed it
        }
    }

    // `v.Trim()`, `s.Split(",")` (round E5, X8): a public function of okay.text whose first parameter is a string_view,
    // called with the receiver (a string's view) first. Null when okay.text has no such function.
    const Type* TextMethod(Expr& e, const std::string& member, const Type* bt, Expr& callee) {
        ModScope& t = ScopeOf("okay.text");
        auto fi = t.funcs.find(member);
        if (fi == t.funcs.end()) return nullptr;
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(fi->second)];
        if (!g.decl->isPublic || g.decl->params.empty() || g.params.empty() || g.params[0] != strT) return nullptr;
        std::unique_ptr<Expr> recv = TakeReceiver(e);
        recv->ty = bt;
        if (IsTextString(bt)) {  // a string: its bytes, as a view of it
            auto view = std::make_unique<Expr>(MakeNode(ExprKind::Call, recv->line, recv->col));
            ToMethodCall(*view, std::move(recv), "AsStr", {});
            recv = std::move(view);
        }
        callee.kind = ExprKind::Name;
        callee.text = member;
        callee.qual = "okay.text";
        callee.kids.clear();
        e.kids.insert(e.kids.begin() + 1, std::move(recv));
        return Call(e);
    }
    // ---- round E6: ranges. `for i in a..b body` is `{ T $end = b  for (T i = a; i < $end; i++) body }` with i read
    // only in the body; T is the type of the ends (int when both are literals that fit, else the type the other end
    // has). b is worked out once, before the loop; `i < $end` before each turn, so i never steps past b (no overflow).
    const Type* RangeType(Expr& r) {
        Expr& lo = *r.kids[0];
        Expr& hi = *r.kids[1];
        const Type* ht = nullptr;
        const Type* lt = nullptr;
        if (!IsAnyLiteral(hi)) {
            ht = Check(hi, nullptr);
            hi.prechecked = true;
        }
        if (!IsAnyLiteral(lo)) {
            lt = Check(lo, ht);
            lo.prechecked = true;
        }
        const Type* t = lt ? lt : ht;
        if (!t) {
            i128 a = Eval(lo, i64), b = Eval(hi, i64);
            t = Fits(a, i32) && Fits(b, i32) ? i32 : i64;
        }
        if (lt && ht && lt != ht)
            FailAt("OS2002", r, "the two ends of a range have different types (" + lt->name + " and " + ht->name +
                                    "): convert one with `as`");
        if (!t->IsInt())
            FailAt("OS2002", r, (r.text == "repeat" ? "`repeat` needs a whole number of times, found " :
                                                      "a range walks whole numbers, found ") + t->name);
        return t;
    }
    std::unique_ptr<Expr> NameNode(const std::string& name, int line, int col) {
        auto n = std::make_unique<Expr>(MakeNode(ExprKind::Name, line, col));
        n->text = name;
        return n;
    }
    std::unique_ptr<TypeRef> TypeRefOf(const Type* t, int line, int col) {
        auto r = std::make_unique<TypeRef>();
        r->name = "$type" + std::to_string(typeRefs_.size());
        r->line = line;
        r->col = col;
        typeRefs_[r->name] = t;
        return r;
    }
    std::map<std::string, const Type*> typeRefs_;  // the types the checker names in code it makes (`$typeN`)
    void RangeLoop(Stmt& s) {
        Expr& r = *s.expr;
        if (!s.idxName.empty())
            Fail("OS2163", s.idxLine, s.idxCol, "a range gives one number per turn: `for " + s.name + " in a..b`");
        if (s.byRef) Fail("OS2161", s.line, s.col, "a range's numbers are values: leave `ref` out");
        const Type* t = RangeType(r);
        const int line = s.line, col = s.col;
        auto block = std::make_unique<Stmt>();
        block->kind = StmtKind::Block;
        block->line = line;
        block->col = col;
        std::unique_ptr<Expr> end;
        if (IsAnyLiteral(*r.kids[1])) {
            end = std::move(r.kids[1]);
        } else {
            const std::string en = "$end" + std::to_string(++interpCount_);
            auto d = std::make_unique<Stmt>();
            d->kind = StmtKind::VarDecl;
            d->line = line;
            d->col = col;
            d->name = en;
            d->nameLine = line;
            d->nameCol = col;
            d->declType = TypeRefOf(t, line, col);
            d->expr = std::move(r.kids[1]);
            block->body.push_back(std::move(d));
            end = NameNode(en, line, col);
        }
        auto loop = std::make_unique<Stmt>();
        loop->kind = StmtKind::For;
        loop->line = line;
        loop->col = col;
        loop->rangeVar = true;
        loop->init = std::make_unique<Stmt>();
        loop->init->kind = StmtKind::VarDecl;
        loop->init->line = s.nameLine;
        loop->init->col = s.nameCol;
        loop->init->name = s.name;
        loop->init->nameLine = s.nameLine;
        loop->init->nameCol = s.nameCol;
        loop->init->declType = TypeRefOf(t, line, col);
        loop->init->expr = std::move(r.kids[0]);
        loop->expr = std::make_unique<Expr>(MakeNode(ExprKind::Binary, r.line, r.col));
        loop->expr->op = "<";
        loop->expr->kids.push_back(NameNode(s.name, r.line, r.col));
        loop->expr->kids.push_back(std::move(end));
        loop->step = std::make_unique<Stmt>();
        loop->step->kind = StmtKind::IncDec;
        loop->step->line = line;
        loop->step->col = col;
        loop->step->op = "++";
        loop->step->opLine = line;
        loop->step->opCol = col;
        loop->step->target = NameNode(s.name, line, col);
        loop->loop = std::move(s.loop);
        NameFrom(*loop, s);
        block->body.push_back(std::move(loop));
        s = std::move(*block);
        Statement(s);
    }
    // ---- round E6 (X21): `ref var x = place` and `ref T x = place`: x is the place itself, not a copy (as a `ref`
    // parameter is). The place must already exist: a variable, a field or an item of one, an item of an array or slice,
    // or a call with a `ref` result (`list.At(i)`, `list[i]`, `map.At(key)`). Like a `match` name, x points into its
    // variable: changing, moving or lending that variable with `ref` ends x (it cannot be read again), so x never sees
    // memory that moved. x can be changed when the place can (`At`, a changeable variable); else it is read only.
    void RefLocal(Stmt& s) {
        CheckNewName(s.name, s.nameLine, s.nameCol);
        Expr& place = *s.expr;
        const Type* want = s.declType ? Resolve(*s.declType, *mod) : nullptr;
        const Type* t = Check(place, nullptr);
        if (want && want != t)
            FailAt("OS2002", place, "`ref " + want->name + " " + s.name + "` names a place of type " + t->name +
                                        ": the type of a `ref` local is the place's own");
        const Expr* root = &place;
        while (root->kind == ExprKind::Field ||
               (root->kind == ExprKind::Index && root->kids[0]->ty && root->kids[0]->ty->kind == Type::Kind::Array))
            root = root->kids[0].get();
        bool changeable = false;
        int lent = -1;
        auto varCanChange = [&](int v) {
            const VarInfo& vi = fn->vars[static_cast<std::size_t>(v)];
            return !vi.readOnly && (!vi.isParam || vi.mode != ParamMode::Read || (vi.isRef && vi.refLocal));
        };
        if (root->kind == ExprKind::Name && root->var >= 0 && root->global < 0 && root->builtin == 0) {
            lent = root->var;
            changeable = varCanChange(lent) && !(root != &place && root->ty && root->ty->isClass);
            if (place.kind == ExprKind::Field) {
                for (const Expr* f = &place; f->kind == ExprKind::Field; f = f->kids[0].get())
                    if (f->kids[0]->ty && f->kids[0]->ty->isClass)
                        FailAt("OS2161", place, "`ref` cannot name a field of a class object (other references may end "
                                                "or change it): copy the value, or name the object");
            }
        } else if (root->kind == ExprKind::Call && root->refPlace) {
            const Expr* recv = root->kids[0]->kind == ExprKind::Field && !root->kids[0]->kids.empty() ? root->kids[0]->kids[0].get() : nullptr;
            lent = recv ? RootVar(recv) : -1;
            // design note 101: a place inside a place (`s.actions.At(i).bindings.At(j)`, `grid.At(i).At(j)`): its
            // variable through the calls, as design note 98's places are (a change apart from the path leaves x usable)
            if (lent < 0 && recv && !(recv->ty && recv->ty->isClass) && ClassRoot(recv) < 0) {
                const Loc where = LocOf(recv, false);
                if (where.root >= 0) lent = where.root;
            }
            if (recv && recv->ty && recv->ty->isClass)
                FailAt("OS2161", place, "`ref` cannot name an item of a class object (other references may change it)");
            const FuncInfo& g = P.funcs[static_cast<std::size_t>(root->callee)];
            if (g.refChangeable) changeable = true;
            else if (root->fromIndex && recv && lent >= 0 && varCanChange(lent) && !s.rangeVar) {
                Changeable(*root);  // `ref var x = list[i]`: list.At(i), so x can change the item
                changeable = true;
            }
            if (lent < 0 && recv && recv->kind != ExprKind::Name)
                FailAt("OS2161", place, "`ref` names a place inside a variable: call this on a variable (`ref var x = items.At(i)`)");
        } else if (root->kind == ExprKind::Index && root->kids[0]->ty && root->kids[0]->ty->kind == Type::Kind::Slice) {
            lent = RootVar(root->kids[0].get());
            changeable = !root->kids[0]->ty->readOnly;  // a slice's items can be changed through it (not `const T[]`'s)
        } else if (root->kind == ExprKind::Unary && root->op == "*") {
            changeable = true;  // unsafe code's own memory
        } else if (root->kind == ExprKind::Name && root->global >= 0) {
            if (const Expr* ca = ConstArrayRoot(*root)) ConstArrayChanged(*ca, place, "`ref` cannot name a place in it");
            changeable = true;
        } else {
            FailAt("OS2161", place, "`ref` names a place that already exists (a variable, a field, an item, or a call with "
                                    "a `ref` result such as `items.At(i)`), not a new value: write `var " + s.name + " = ..`");
        }
        if (root->kind == ExprKind::Name && root->var >= 0 && !t->IsAggregate())
            fn->vars[static_cast<std::size_t>(root->var)].addrTaken = true;  // its address is taken
        s.var = NewVar(s.name, t, s.nameLine, false, s.nameCol);
        VarInfo& v = fn->vars[static_cast<std::size_t>(s.var)];
        v.isRef = true;
        v.refLocal = true;
        v.borrowed = true;
        v.readOnly = !changeable || s.rangeVar;
        v.lentFrom = lent;
        if (lent >= 0) {  // design note 98: where in `lent` the place is (a change elsewhere in it leaves v usable)
            const Loc where = LocOf(&place, false);
            if (where.root == lent) {
                VarInfo& w = fn->vars[static_cast<std::size_t>(s.var)];
                w.lentPathKnown = true;
                for (const Step& st : where.steps) w.lentPath.push_back(st.s);
            }
        }
        if (SeesText(t)) {  // round E5, the view rule: what the place looks into
            std::vector<int> roots;
            ViewRoots(place, roots);
            v.viewRoots = roots;
        }
        MarkSet(s.var);
    }
    // ---- round E6 (X18): `var (a, b) = value` takes a tuple apart: `var $t = value`, then each name is a copy of its
    // item (a `ref` into $t for an item that owns something, which $t keeps and cleans up). `_` skips an item.
    // The name of the okay.core generic struct `t` is made from (Tuple2, Event, ...), or null when it is not one.
    const std::string* CoreTemplateName(const Type* t) const {
        if (!t || t->kind != Type::Kind::Struct || t->isClass) return nullptr;
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        if (si.templ < 0 || si.module != "okay.core") return nullptr;
        return &P.structs[static_cast<std::size_t>(si.templ)].name;
    }
    bool IsTuple(const Type* t) const {
        const std::string* n = CoreTemplateName(t);
        return n && n->compare(0, 5, "Tuple") == 0;
    }
    void Destructure(Stmt& s) {
        const int line = s.line, col = s.col;
        auto hold = std::make_unique<Stmt>();
        hold->kind = StmtKind::VarDecl;
        hold->line = line;
        hold->col = col;
        hold->name = "$tuple" + std::to_string(++interpCount_);
        hold->nameLine = s.nameLine;
        hold->nameCol = s.nameCol;
        hold->expr = std::move(s.expr);
        Statement(*hold);
        const Type* t = fn->vars[static_cast<std::size_t>(hold->var)].type;
        if (!IsTuple(t))
            Fail("OS2162", s.nameLine, s.nameCol, "`var (" + s.names[0] + ", ..) = ..` takes a tuple apart, found " + t->name);
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        if (si.fields.size() != s.names.size())
            Fail("OS2162", s.nameLine, s.nameCol, "this tuple " + t->name + " has " + Plural(si.fields.size(), "item") +
                                                      ", and " + std::to_string(s.names.size()) + " names are given");
        const std::string holder = hold->name;
        s.body.push_back(std::move(hold));
        for (std::size_t i = 0; i < s.names.size(); ++i) {
            if (s.names[i] == "_") continue;
            auto d = std::make_unique<Stmt>();
            d->kind = StmtKind::VarDecl;
            d->line = line;
            d->col = col;
            d->name = s.names[i];
            d->nameLine = s.nameLine;
            d->nameCol = s.nameCol;
            d->byRef = NeedsCleanup(si.fields[i].type);
            d->expr = std::make_unique<Expr>(MakeNode(ExprKind::Field, s.nameLine, s.nameCol));
            d->expr->text = si.fields[i].name;
            d->expr->qual = "$tuple";  // the compiler's own reading of an item
            d->expr->kids.push_back(NameNode(holder, s.nameLine, s.nameCol));
            Statement(*d);
            s.body.push_back(std::move(d));
        }
        s.names.clear();
        s.expr.reset();
        s.var = -1;
    }
    // `(a, b)`: a value of the tuple type (A, B), made as okay.core's Tuple2 { item0 = a, item1 = b } (round E6, X18).
    const Type* TupleType(const std::vector<const Type*>& items, int line, int col) {
        TypeRef r;
        r.kind = TypeRef::Kind::Named;
        r.name = "$tuple";
        r.line = line;
        r.col = col;
        for (const Type* t : items) r.args.push_back(TypeRefOf(t, line, col));
        return Resolve(r, *mod);
    }
    const Type* TupleValue(Expr& e, const Type* want) {
        if (e.kids.size() > 4)
            Fail("OS2162", e.line, e.col, "a tuple has at most 4 items: use a struct, whose fields have names");
        const StructInfo* ws = IsTuple(want) && P.structs[static_cast<std::size_t>(want->structId)].fields.size() == e.kids.size()
                                   ? &P.structs[static_cast<std::size_t>(want->structId)] : nullptr;
        std::vector<const Type*> items;
        for (std::size_t i = 0; i < e.kids.size(); ++i) {
            const Type* t = Check(*e.kids[i], ws ? ws->fields[i].type : nullptr);
            if (t == voidT) FailAt("OS2002", *e.kids[i], "expected a value, found void");
            e.kids[i]->prechecked = true;
            items.push_back(ws ? ws->fields[i].type : t);
        }
        const Type* tt = TupleType(items, e.line, e.col);
        e.kind = ExprKind::StructLit;
        e.text = TypeRefOf(tt, e.line, e.col)->name;
        for (std::size_t i = 0; i < e.kids.size(); ++i) {
            e.fieldNames.push_back("item" + std::to_string(i));
            e.fieldLines.push_back(e.kids[i]->line);
            e.fieldCols.push_back(e.kids[i]->col);
        }
        return StructLit(e);
    }
    // ---- round E6 (X9): queries. `xs.Keep((x) => x > 3).Convert((x) => x * 2).Total()` and `foreach (x in
    // xs.Keep(..))` are compiled into the one loop a person writes by hand (design note 70): the source's own loop
    // (a List's, a Map's, an array's, a slice's, text's, a range's, a walk with Next(), or Iterate's), each lambda's
    // body in place with its parameters reading the item, and the result built in a hidden variable. Nothing is stored
    // between the steps and nothing is called through a function value, so a query costs what that loop costs; nothing
    // is allocated until a step that makes a List, a Map or a string (ToList, Sorted, Unique, Grouped, Joined). The
    // names are our own (owner default 4 of the expressiveness plan).
    static bool QueryViewOp(const std::string& n) { return okayscript::QueryViewStep(n); }  // one list with the VM
    // Design note 126: `Count` and `Find`, the names the script VM and the roadmap use, are CountOf and FindFirst.
    static std::string QueryOpName(const std::string& n) {
        return n == "Count" ? "CountOf" : n == "Find" ? "FindFirst" : n;
    }
    static bool QueryResultOp(const std::string& n) { return okayscript::QueryResultStep(n); }
    struct QStep {
        std::string op;       // the step (QueryOpName: CountOf for `Count`)
        std::string written;  // the name as written
        Expr* call = nullptr;
        std::size_t args() const { return call->kids.size() - 1; }
        Expr& arg(std::size_t i) const { return *call->kids[i + 1]; }
    };
    // The item a step works on: one name (or two: an index or a key, then the value), its types where known, and
    // whether its variable owns its value (a Convert's result) or only lends it (the source's items).
    struct QItem {
        std::vector<std::string> names;
        std::vector<const Type*> types;
        bool owned = false;
    };
    enum QKind { kQList = 1, kQMap, kQArray, kQSlice, kQText, kQWalk, kQRange, kQIterate };
    struct QSource {
        int kind = 0;
        Expr* expr = nullptr;
        std::unique_ptr<Expr>* slot = nullptr;  // what owns the source in the chain (it moves into the loop)
        std::vector<const Type*> items;
    };
    int queryCount_ = 0;
    std::string QName(const char* what) { return std::string("$") + what + std::to_string(++queryCount_); }
    // A name before a query's step that is not a value (`lib.Total()`: lib is a module or an import alias;
    // `Shape.Total()`: an enum): the call is that module's function or that enum's member, not a query.
    bool NamesNoValue(const Expr& e) {
        if (e.kind != ExprKind::Name || !e.qual.empty() || Lookup(e.text) != -1) return false;
        return IsImportAlias(e.text) || EnumOfName(e);
    }
    // `top` is a chain of query steps on a source: the steps, first to last, and the source. The chain stops at a
    // module's function whose name is also a step (`lib.First(5).Keep(..)`: the source is the value lib.First returns).
    bool QueryChain(Expr& top, std::vector<QStep>& steps, Expr*& src) {
        Expr* cur = &top;
        while (cur->kind == ExprKind::Call && cur->kids[0]->kind == ExprKind::Field && !cur->kids[0]->kids.empty() &&
               (QueryViewOp(cur->kids[0]->text) || QueryResultOp(cur->kids[0]->text)) && !cur->tryKind && !cur->spawn &&
               cur->kids[0]->typeArgs.empty() && !NamesNoValue(*cur->kids[0]->kids[0])) {
            QStep st;
            st.written = cur->kids[0]->text;
            st.op = QueryOpName(st.written);
            st.call = cur;
            steps.insert(steps.begin(), st);
            cur = cur->kids[0]->kids[0].get();
        }
        src = cur;
        // a result in the middle (`xs.Sorted().First(3)`) is a value: the query starts after it, from it
        for (std::size_t k = steps.size(); k-- > 1;)
            if (QueryResultOp(steps[k - 1].op)) {
                src = steps[k - 1].call;
                steps.erase(steps.begin(), steps.begin() + static_cast<std::ptrdiff_t>(k));
                break;
            }
        return !steps.empty();
    }
    // What a query walks, checked; false (and the source left checked, for the call's own check) when it is not a
    // source a query knows, or a type of the program's own that has a method of the first step's name.
    bool QuerySourceOf(Expr& src, const std::string& first, QSource& out) {
        out.expr = &src;
        if (src.kind == ExprKind::Range) {
            out.kind = kQRange;
            out.items = {RangeType(src)};
            return true;
        }
        if (src.kind == ExprKind::Call && src.kids[0]->kind == ExprKind::Name && src.kids[0]->text == "Iterate" &&
            src.kids[0]->qual.empty() && Lookup("Iterate") == -1 && !mod->funcs.count("Iterate")) {
            if (src.kids.size() != 3)
                Fail("OS2005", src.line, src.col, "`Iterate(start, step)` takes 2 arguments, got " + std::to_string(src.kids.size() - 1));
            const Type* t = Check(*src.kids[1], nullptr);
            src.kids[1]->prechecked = true;
            if (t == voidT) FailAt("OS2002", *src.kids[1], "expected a value, found void");
            out.kind = kQIterate;
            out.items = {t};
            return true;
        }
        const Type* t = Check(src, nullptr);
        src.prechecked = true;
        src.ty = t;
        if (const int ck = CollectionKind(t)) {
            if (P.structs[static_cast<std::size_t>(t->structId)].methods.count(first)) return false;
            out.kind = ck == 1 ? kQList : kQMap;
            out.items = ck == 1 ? std::vector<const Type*>{CollectionArg(t, 0)}
                                : std::vector<const Type*>{CollectionArg(t, 0), CollectionArg(t, 1)};
            return true;
        }
        if ((t->kind == Type::Kind::Array && !t->simd) || t->kind == Type::Kind::Slice) {  // a SIMD vector has its own
            out.kind = t->kind == Type::Kind::Array ? kQArray : kQSlice;
            out.items = {t->elem};
            return true;
        }
        if (t == strT || IsTextString(t)) {
            if (IsTextString(t) && P.structs[static_cast<std::size_t>(t->structId)].methods.count(first)) return false;
            if (ScopeOf("okay.text").funcs.count(first)) return false;  // okay.text's own (`s.CountOf("ab")`)
            out.kind = kQText;
            out.items = {charT};
            return true;
        }
        if (t->kind == Type::Kind::Struct && !t->isClass) {
            const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
            auto nx = si.methods.find("Next");
            if (nx == si.methods.end() || si.methods.count(first)) return false;
            const FuncInfo& g = P.funcs[static_cast<std::size_t>(nx->second)];
            if (!g.result || !OptElem(g.result)) return false;
            out.kind = kQWalk;
            out.items = {OptElem(g.result)};
            return true;
        }
        return false;
    }
    // ---- events (design note 73, section 73.9) -------------------------------------------------------------------
    // `event Name(T a)` is okay.core's Event<(T) => void>; `+=` and `-=` on one call Subscribe and Unsubscribe; `emit`
    // is written out here as the loop over its handlers. Error codes OS2220-OS2224 (OS2225-OS2229 are kept free).
    const Type* EventOf(const TypeRef& r, const ModScope& ms) {
        const ModScope& core = ScopeOf("okay.core");
        auto t = core.structs.find("Event");
        if (t == core.structs.end()) Fail("OS2001", r.line, r.col, "okay.core has no Event");
        const Type* f = Resolve(*r.args[0], ms);
        for (const Type* p : f->fparams)
            if (p == voidT) Fail("OS2222", r.line, r.col, "an event's parameter cannot be void");
        instLine_ = r.line;
        instCol_ = r.col;
        return InstStruct(t->second, {f});
    }
    bool IsEvent(const Type* t) const {
        const std::string* n = CoreTemplateName(t);
        return n && *n == "Event";
    }
    // The function type (T, U) => void an event's handlers have.
    const Type* EventFn(const Type* ev) const {
        return P.structs[static_cast<std::size_t>(ev->structId)].targs[0];
    }
    // A place `emit` and `+=` may name again: a name, or fields of one (`this.Died`, `player.hud.Changed`).
    static bool EventPlace(const Expr& e) {
        if (e.kind == ExprKind::Name) return true;
        return e.kind == ExprKind::Field && e.kids.size() == 1 && EventPlace(*e.kids[0]);
    }
    void EventAssign(Stmt& s) {
        Expr& target = *s.target;
        if (!EventPlace(target))
            FailAt("OS2224", target, "subscribe to an event through a name or a field (`player.Died += f`)");
        const bool add = s.op == "+=";
        std::vector<std::unique_ptr<Expr>> args;
        args.push_back(std::move(s.expr));
        auto call = QCall(CloneExpr(&target), add ? "Subscribe" : "Unsubscribe", std::move(args), target);
        s.kind = StmtKind::ExprStmt;
        s.op.clear();
        s.target.reset();
        s.expr = std::move(call);
        Statement(s);
    }
    void Emit(Stmt& s) {
        Expr& call = *s.expr;
        Expr& callee = *call.kids[0];
        if (!EventPlace(callee))
            FailAt("OS2224", callee, "`emit` raises an event named by a name or a field (`emit player.Died(5)`)");
        const Type* ev = nullptr;
        {
            auto probe = CloneExpr(&callee);
            ev = Check(*probe, nullptr);
        }
        if (!IsEvent(ev))
            FailAt("OS2220", callee, "`emit` raises an event; `" + PlaceText(callee) + "` is " + ev->name +
                                         " (declare one with `event " + callee.text + "(..)`)");
        const Type* fnT = EventFn(ev);
        const std::size_t nargs = call.kids.size() - 1;
        if (nargs != fnT->fparams.size())
            FailAt("OS2221", call, "this event takes " + Plural(fnT->fparams.size(), "argument") + " (" + ev->name +
                                       "), got " + std::to_string(nargs));
        for (std::size_t i = 1; i < call.kids.size(); ++i)
            if (call.kids[i]->refArg || call.kids[i]->ownArg)
                FailAt("OS2222", *call.kids[i], "an event's handlers get its arguments lent: leave out `ref` and `own`");
        const Expr& at = call;
        const std::string tag = std::to_string(++interpCount_);
        std::vector<std::unique_ptr<Stmt>> body;
        // each argument once, before any handler runs: a name, a field of one or a constant as it is, else a hidden
        // variable of the parameter's type
        std::vector<std::unique_ptr<Expr>> vals;
        for (std::size_t i = 1; i < call.kids.size(); ++i) {
            std::unique_ptr<Expr>& a = call.kids[i];
            if (EventPlace(*a) || IsAnyLiteral(*a)) {
                vals.push_back(std::move(a));
                continue;
            }
            const std::string vn = "$emitArg" + tag + "_" + std::to_string(i);
            body.push_back(QDecl(vn, std::move(a), fnT->fparams[i - 1], at));
            vals.push_back(QName(vn, at));
        }
        const std::string nName = "$emitN" + tag, iName = "$emitI" + tag, hName = "$emitH" + tag;
        body.push_back(QDecl(nName, QCall(CloneExpr(&callee), "EmitBegin", {}, at), u64, at));
        auto loop = QStmt(StmtKind::For, at);
        loop->init = QDecl(iName, MetaLiteral(ExprKind::Int, at, "0"), u64, at);
        loop->expr = QBin("<", QName(iName, at), QName(nName, at), at);
        loop->step = QStep1(iName, "++", at);
        std::vector<std::unique_ptr<Stmt>> then;
        {
            auto unsafeS = QStmt(StmtKind::Unsafe, at);
            std::vector<std::unique_ptr<Expr>> idx;
            idx.push_back(QName(iName, at));
            unsafeS->body.push_back(QDecl(hName, QCall(CloneExpr(&callee), "EmitAt", std::move(idx), at), nullptr, at));
            auto fn = MetaLiteral(ExprKind::Index, at, "");
            fn->kids.push_back(QName(hName, at));
            fn->kids.push_back(MetaLiteral(ExprKind::Int, at, "0"));
            auto run = std::make_unique<Expr>(MakeNode(ExprKind::Call, at.line, at.col));
            run->kids.push_back(std::move(fn));
            for (auto& v : vals) run->kids.push_back(std::move(v));
            unsafeS->body.push_back(QExprStmt(std::move(run), at));
            then.push_back(std::move(unsafeS));
        }
        std::vector<std::unique_ptr<Expr>> liveArgs;
        liveArgs.push_back(QName(iName, at));
        std::vector<std::unique_ptr<Stmt>> loopBody;
        loopBody.push_back(QIf(QCall(CloneExpr(&callee), "EmitLive", std::move(liveArgs), at), std::move(then), {}, false, at));
        loop->loop = QBlock(std::move(loopBody), at);
        body.push_back(std::move(loop));
        body.push_back(QExprStmt(QCall(CloneExpr(&callee), "EmitEnd", {}, at), at));
        s.kind = StmtKind::Block;
        s.expr.reset();
        s.body = std::move(body);
        Statement(s);
    }

    // ---- code the query is made of (each node at the step's position, so a message points at the step)
    static std::unique_ptr<Stmt> QStmt(StmtKind k, const Expr& at) {
        auto s = std::make_unique<Stmt>();
        s->kind = k;
        s->line = at.line;
        s->col = at.col;
        s->nameLine = at.line;
        s->nameCol = at.col;
        s->opLine = at.line;
        s->opCol = at.col;
        return s;
    }
    std::unique_ptr<Stmt> QDecl(const std::string& name, std::unique_ptr<Expr> init, const Type* t, const Expr& at) {
        auto d = QStmt(StmtKind::VarDecl, at);
        d->name = name;
        if (t) d->declType = TypeRefOf(t, at.line, at.col);
        d->expr = std::move(init);
        return d;
    }
    static std::unique_ptr<Expr> QName(const std::string& n, const Expr& at) { return MetaLiteral(ExprKind::Name, at, n); }
    static std::unique_ptr<Expr> QBin(const char* op, std::unique_ptr<Expr> a, std::unique_ptr<Expr> b, const Expr& at) {
        auto e = MetaLiteral(ExprKind::Binary, at, "");
        e->op = op;
        e->kids.push_back(std::move(a));
        e->kids.push_back(std::move(b));
        return e;
    }
    static std::unique_ptr<Expr> QNot(std::unique_ptr<Expr> a, const Expr& at) {
        auto e = MetaLiteral(ExprKind::Unary, at, "");
        e->op = "!";
        a->parens = true;
        e->kids.push_back(std::move(a));
        return e;
    }
    static std::unique_ptr<Expr> QBool(bool v, const Expr& at) {
        auto e = MetaLiteral(ExprKind::Bool, at, "");
        e->boolValue = v;
        return e;
    }
    static std::unique_ptr<Expr> QCall(std::unique_ptr<Expr> recv, const std::string& m, std::vector<std::unique_ptr<Expr>> args,
                                       const Expr& at) {
        auto e = std::make_unique<Expr>(MakeNode(ExprKind::Call, at.line, at.col));
        ToMethodCall(*e, std::move(recv), m, std::move(args));
        return e;
    }
    std::unique_ptr<Stmt> QAssign(std::unique_ptr<Expr> target, const char* op, std::unique_ptr<Expr> v, const Expr& at) {
        auto s = QStmt(StmtKind::Assign, at);
        s->op = op;
        s->target = std::move(target);
        s->expr = std::move(v);
        return s;
    }
    static std::unique_ptr<Stmt> QStep1(const std::string& name, const char* op, const Expr& at) {
        auto s = QStmt(StmtKind::IncDec, at);
        s->op = op;
        s->target = QName(name, at);
        return s;
    }
    static std::unique_ptr<Stmt> QExprStmt(std::unique_ptr<Expr> e, const Expr& at) {
        auto s = QStmt(StmtKind::ExprStmt, at);
        s->expr = std::move(e);
        return s;
    }
    static std::unique_ptr<Stmt> QBlock(std::vector<std::unique_ptr<Stmt>> body, const Expr& at) {
        auto b = QStmt(StmtKind::Block, at);
        b->body = std::move(body);
        return b;
    }
    static std::unique_ptr<Stmt> QIf(std::unique_ptr<Expr> cond, std::vector<std::unique_ptr<Stmt>> then,
                                     std::vector<std::unique_ptr<Stmt>> els, bool hasElse, const Expr& at) {
        auto s = QStmt(StmtKind::If, at);
        s->expr = std::move(cond);
        s->thenS = QBlock(std::move(then), at);
        if (hasElse) s->elseS = QBlock(std::move(els), at);
        return s;
    }
    // Rename the names of `e` (and of statements and lambdas inside it) that `ren` lists: a lambda's parameters
    // become the item's names. A name cannot be declared twice in one function, so no inner name hides one of these.
    static void QRename(Expr& e, const std::map<std::string, std::string>& ren) {
        if (e.kind == ExprKind::Name && e.qual.empty()) {
            auto it = ren.find(e.text);
            if (it != ren.end()) e.text = it->second;
        }
        for (auto& k : e.kids)
            if (k) QRename(*k, ren);
        if (e.orElse) QRename(*e.orElse, ren);
        if (e.lambda && e.lambda->body) QRenameStmt(*e.lambda->body, ren);
        if (e.stmt) QRenameStmt(*e.stmt, ren);
        if (e.pattern) QRenamePattern(*e.pattern, ren);
    }
    static void QRenamePattern(Pattern& p, const std::map<std::string, std::string>& ren) {
        if (p.literal) QRename(*p.literal, ren);
        if (p.high) QRename(*p.high, ren);
        for (Pattern& sp : p.subs) QRenamePattern(sp, ren);
    }
    static void QRenameStmt(Stmt& s, const std::map<std::string, std::string>& ren) {
        for (auto& b : s.body)
            if (b) QRenameStmt(*b, ren);
        for (Expr* e : {s.expr.get(), s.target.get(), s.choice.get()})
            if (e) QRename(*e, ren);
        for (Stmt* c : {s.thenS.get(), s.elseS.get(), s.loop.get(), s.init.get(), s.step.get()})
            if (c) QRenameStmt(*c, ren);
        for (auto& cv : s.caseValues)
            for (auto& v : cv)
                if (v) QRename(*v, ren);
        for (MatchArm& a : s.arms) {
            QRenamePattern(a.pattern, ren);
            if (a.guard) QRename(*a.guard, ren);
            if (a.body) QRenameStmt(*a.body, ren);
        }
    }
    // The expression a lambda gives (`(x) => x > 3`, or `(x) => { return x > 3 }`); OS2164 for anything longer.
    static const Expr& QLambdaValue(const Expr& lam, const QStep& st) {
        const FuncDecl& d = *lam.lambda;
        if (lam.owning)
            FailAt("OS2164", lam, "a lambda in a query is used where it is written: leave `own` out");
        if (!d.body || d.body->body.size() != 1 || d.body->body[0]->kind != StmtKind::Return || !d.body->body[0]->expr)
            FailAt("OS2164", lam, "a lambda given to `" + st.op + "` is one expression (`(x) => x.hp > 0`): put longer "
                                  "work in a function and call it there (`(x) => Worth(x)`)");
        return *d.body->body[0]->expr;
    }
    // `f` applied to the item: a lambda's expression with its parameters reading the item's names (a typed parameter,
    // or one parameter given a key and a value, gets a variable of its own, declared in `out`), or a call of a function
    // value with the item.
    std::unique_ptr<Expr> QApply(const Expr& f, const QItem& it, const QStep& st, std::vector<std::unique_ptr<Stmt>>& out,
                                 const std::string& accName = "") {
        std::vector<std::string> names = it.names;
        if (!accName.empty()) names.insert(names.begin(), accName);  // Combine: the total so far, then the item
        if (f.kind != ExprKind::Lambda) {
            if (f.kind != ExprKind::Name && f.kind != ExprKind::Field)
                FailAt("OS2164", f, "`" + st.op + "` takes a lambda, a function's name or a variable holding a function value");
            auto call = std::make_unique<Expr>(MakeNode(ExprKind::Call, f.line, f.col));
            call->kids.push_back(CloneExpr(&f));
            for (const std::string& n : names) call->kids.push_back(QName(n, f));
            return call;
        }
        const FuncDecl& d = *f.lambda;
        auto body = CloneExpr(&QLambdaValue(f, st));
        std::map<std::string, std::string> ren;
        auto bind = [&](const Param& p, const std::string& name) {
            if (!p.type) {
                ren[p.name] = name;
                return;
            }
            const std::string own = QName("p");  // a typed parameter: a variable of that type
            auto decl = QDecl(own, QName(name, f), nullptr, f);
            decl->declType = CloneType(p.type.get());
            const Type* pt = Resolve(*p.type, *mod);
            decl->byRef = NeedsCleanup(pt);
            out.push_back(std::move(decl));
            ren[p.name] = own;
        };
        if (d.params.size() == names.size()) {
            for (std::size_t i = 0; i < names.size(); ++i) bind(d.params[i], names[i]);
        } else if (accName.empty() && d.params.size() == 1 && names.size() > 1) {
            const std::string t = QName("t");  // one parameter for a key and a value (or an index and an item): a tuple
            auto tup = MetaLiteral(ExprKind::Tuple, f, "");
            for (const std::string& n : names) tup->kids.push_back(QName(n, f));
            out.push_back(QDecl(t, std::move(tup), nullptr, f));
            bind(d.params[0], t);
        } else {
            FailAt("OS2164", f, "this lambda takes " + Plural(d.params.size(), "value") + ", and `" + st.op + "` gives it " +
                                    std::to_string(names.size()) +
                                    (names.size() == 2 && accName.empty() ? " (a key and a value, or an index and an item)" : ""));
        }
        QRename(*body, ren);
        body->parens = true;
        return body;
    }
    // The type `f` gives for an item of types `in` (worked out on a copy of the lambda, which is then forgotten: the
    // query uses its expression in place).
    const Type* QResultType(const Expr& f, const std::vector<const Type*>& in, const QStep& st, const Type* acc = nullptr) {
        std::vector<const Type*> ps = in;
        if (acc) ps.insert(ps.begin(), acc);
        if (f.kind == ExprKind::Lambda) {
            QLambdaValue(f, st);
            if (!acc && f.lambda->params.size() == 1 && in.size() > 1) ps = {TupleType(in, f.line, f.col)};
            if (f.lambda->params.size() != ps.size())
                FailAt("OS2164", f, "this lambda takes " + Plural(f.lambda->params.size(), "value") + ", and `" + st.op +
                                        "` gives it " + std::to_string(ps.size()));
        }
        auto c = CloneExpr(&f);
        std::vector<char> taken;
        for (const VarInfo& v : fn->vars) taken.push_back(v.addrTaken);
        const std::size_t before = P.funcs.size();
        const Type* ft = nullptr;
        if (c->kind == ExprKind::Lambda) {
            for (std::size_t i = 0; i < c->lambda->params.size(); ++i) c->lambda->params[i].type.reset();
            lambdaHint_ = &ps;
            ft = Check(*c, nullptr);
            lambdaHint_ = nullptr;
        } else {
            ft = Check(*c, nullptr);
        }
        for (std::size_t i = 0; i < taken.size() && i < fn->vars.size(); ++i) fn->vars[i].addrTaken = taken[i] != 0;
        for (std::size_t i = before; i < P.funcs.size(); ++i)
            if (P.funcs[i].isLambda || P.funcs[i].closureOf >= 0) P.funcs[i].probe = true;  // never compiled
        if (ft->kind != Type::Kind::Func)
            FailAt("OS2164", f, "`" + st.op + "` takes a function, found " + ft->name);
        return ft->fresult;
    }
    // The statements of one item going through steps[k..] and then `sink`.
    using QSink = std::function<void(std::vector<std::unique_ptr<Stmt>>&, const QItem&)>;
    struct QPlan {
        std::vector<QStep> steps;
        std::size_t end = 0;                              // the steps before it are views
        std::vector<std::vector<std::string>> want;       // per stage: the names the final item should have
        std::vector<std::unique_ptr<Stmt>> pre;           // before the loop
    };
    std::vector<std::string> QNames(const QPlan& q, std::size_t stage, std::size_t arity) {
        if (q.want[stage].size() == arity) return q.want[stage];
        std::vector<std::string> out;
        for (std::size_t i = 0; i < arity; ++i) out.push_back(QName("q"));
        return out;
    }
    std::unique_ptr<Expr> QCount(Expr& n, const char* what, QPlan& q, const Expr& at) {
        if (IsAnyLiteral(n)) return CloneExpr(&n);
        const std::string lim = QName(what);
        q.pre.push_back(QDecl(lim, CloneExpr(&n), u64, at));
        return QName(lim, at);
    }
    void QPipe(QPlan& q, std::size_t k, const QItem& it, std::vector<std::unique_ptr<Stmt>>& out, const QSink& sink) {
        if (k == q.end) {
            sink(out, it);
            return;
        }
        const QStep& st = q.steps[k];
        const Expr& at = *st.call->kids[0];
        auto need = [&](std::size_t n) {
            if (st.args() != n)
                Fail("OS2005", at.line, at.col, "`" + st.op + "` takes " + Plural(n, "argument") + ", got " + std::to_string(st.args()));
        };
        if (st.op == "Keep") {
            need(1);
            auto cond = QApply(st.arg(0), it, st, out);
            std::vector<std::unique_ptr<Stmt>> then;
            QPipe(q, k + 1, it, then, sink);
            out.push_back(QIf(std::move(cond), std::move(then), {}, false, at));
        } else if (st.op == "Convert") {
            need(1);
            auto v = QApply(st.arg(0), it, st, out);
            QItem next;
            next.names = QNames(q, k + 1, 1);
            next.owned = true;
            auto d = QDecl(next.names[0], std::move(v), nullptr, at);
            d->rangeVar = true;  // read only, as a foreach name is
            out.push_back(std::move(d));
            QPipe(q, k + 1, next, out, sink);
        } else if (st.op == "Indexed") {
            need(0);
            const std::string cnt = QName("n");
            auto zero = MetaLiteral(ExprKind::Int, at, "0");
            q.pre.push_back(QDecl(cnt, std::move(zero), u64, at));
            QItem next;
            std::vector<std::string> nn = QNames(q, k + 1, it.names.size() + 1);
            next.names = it.names;
            next.names.insert(next.names.begin(), nn[0]);
            next.owned = it.owned;
            auto d = QDecl(nn[0], QName(cnt, at), nullptr, at);
            d->rangeVar = true;
            out.push_back(std::move(d));
            out.push_back(QStep1(cnt, "++", at));
            QPipe(q, k + 1, next, out, sink);
        } else if (st.op == "First") {
            need(1);
            auto lim = QCount(st.arg(0), "limit", q, at);
            const std::string took = QName("took");
            q.pre.push_back(QDecl(took, MetaLiteral(ExprKind::Int, at, "0"), u64, at));
            std::vector<std::unique_ptr<Stmt>> stop;
            stop.push_back(QStmt(StmtKind::Break, at));
            out.push_back(QIf(QBin("==", QName(took, at), std::move(lim), at), std::move(stop), {}, false, at));
            out.push_back(QStep1(took, "++", at));
            QPipe(q, k + 1, it, out, sink);
        } else if (st.op == "After") {
            need(1);
            const std::string skip = QName("skip");
            auto d = QDecl(skip, CloneExpr(&st.arg(0)), u64, at);
            q.pre.push_back(std::move(d));
            std::vector<std::unique_ptr<Stmt>> skipping, rest;
            skipping.push_back(QStep1(skip, "--", at));
            QPipe(q, k + 1, it, rest, sink);
            out.push_back(QIf(QBin(">", QName(skip, at), MetaLiteral(ExprKind::Int, at, "0"), at), std::move(skipping),
                              std::move(rest), true, at));
        } else if (st.op == "Reversed") {
            Fail("OS2165", at.line, at.col, "`Reversed()` walks a List, an array or a slice from its end: write it first, "
                                            "right after the List, array or slice");
        } else if (st.op == "Paired") {
            need(1);
            Expr& other = st.arg(0);
            const Type* ot = Check(other, nullptr);
            other.prechecked = true;
            other.ty = ot;
            QItem next = it;
            std::vector<std::string> nn = QNames(q, k + 1, it.names.size() + 1);
            const std::string o = nn.back();
            next.names.push_back(o);
            std::vector<std::unique_ptr<Stmt>> then;
            if (CollectionKind(ot) == 1 || ot->kind == Type::Kind::Array || ot->kind == Type::Kind::Slice) {
                if (!PlainPlace(other) && NeedsCleanup(ot))
                    FailAt("OS2165", other, "`Paired` reads this List item by item while the query runs: give it a variable");
                std::string place;
                if (PlainPlace(other)) {
                    place = "";
                } else {
                    place = QName("other");
                    q.pre.push_back(QDecl(place, CloneExpr(&other), nullptr, at));
                }
                auto src = [&]() { return place.empty() ? CloneExpr(&other) : QName(place, at); };
                const std::string pos = QName("at");
                q.pre.push_back(QDecl(pos, MetaLiteral(ExprKind::Int, at, "0"), u64, at));
                auto len = CollectionKind(ot) == 1 ? QCall(src(), "Length", {}, at) : [&] {
                    auto f = std::make_unique<Expr>(MakeNode(ExprKind::Field, at.line, at.col));
                    f->text = "length";
                    f->kids.push_back(src());
                    return f;
                }();
                std::vector<std::unique_ptr<Stmt>> stop;
                stop.push_back(QStmt(StmtKind::Break, at));
                out.push_back(QIf(QBin(">=", QName(pos, at), std::move(len), at), std::move(stop), {}, false, at));
                auto ix = std::make_unique<Expr>(MakeNode(ExprKind::Index, at.line, at.col));
                ix->kids.push_back(src());
                ix->kids.push_back(QName(pos, at));
                auto d = QDecl(o, std::move(ix), nullptr, at);
                d->byRef = true;
                d->rangeVar = true;  // read only
                out.push_back(std::move(d));
                out.push_back(QStep1(pos, "++", at));
                QPipe(q, k + 1, next, out, sink);
            } else if (ot->kind == Type::Kind::Struct && P.structs[static_cast<std::size_t>(ot->structId)].methods.count("Next")) {
                const std::string w = QName("walk");
                q.pre.push_back(QDecl(w, CloneExpr(&other), nullptr, at));
                auto test = MetaLiteral(ExprKind::IsType, at, "");
                test->kids.push_back(QCall(QName(w, at), "Next", {}, at));
                auto pat = std::make_shared<Pattern>();
                pat->kind = Pattern::Kind::Variant;
                pat->name = "Has";
                pat->hasParens = true;
                pat->line = at.line;
                pat->col = at.col;
                Pattern bindp;
                bindp.kind = Pattern::Kind::Bind;
                bindp.name = o;
                bindp.line = at.line;
                bindp.col = at.col;
                pat->subs.push_back(std::move(bindp));
                test->pattern = pat;
                std::vector<std::unique_ptr<Stmt>> stop;
                stop.push_back(QStmt(StmtKind::Break, at));
                QPipe(q, k + 1, next, then, sink);
                out.push_back(QIf(std::move(test), std::move(then), std::move(stop), true, at));
            } else {
                FailAt("OS2165", other, "`Paired` walks a List, an array, a slice or a walk with Next() beside the query, found " + ot->name);
            }
        }
    }
    // The types of the item after steps[0..q.end), worked out from the source's (lambdas on copies: QResultType).
    std::vector<const Type*> QTypes(QPlan& q, const QSource& src) {
        std::vector<const Type*> t = src.items;
        for (std::size_t k = 0; k < q.end; ++k) {
            const QStep& st = q.steps[k];
            if (st.op == "Convert" && st.args() == 1) t = {QResultType(st.arg(0), t, st)};
            else if (st.op == "Indexed") t.insert(t.begin(), u64);
            else if (st.op == "Paired" && st.args() == 1) {
                const Type* ot = Check(st.arg(0), nullptr);
                st.arg(0).prechecked = true;
                st.arg(0).ty = ot;
                if (CollectionKind(ot) == 1) t.push_back(CollectionArg(ot, 0));
                else if (ot->kind == Type::Kind::Array || ot->kind == Type::Kind::Slice) t.push_back(ot->elem);
                else if (ot->kind == Type::Kind::Struct && P.structs[static_cast<std::size_t>(ot->structId)].methods.count("Next"))
                    t.push_back(OptElem(P.funcs[static_cast<std::size_t>(P.structs[static_cast<std::size_t>(ot->structId)].methods.at("Next"))].result));
            }
        }
        return t;
    }
    // The source's loop around the item's statements: a foreach (List, Map, array, slice, text, walk, range), a
    // backwards index loop (Reversed), or Iterate's loop.
    std::unique_ptr<Stmt> QLoop(QPlan& q, QSource& src, const QSink& sink, bool reversed, std::size_t first) {
        const Expr& at = *src.expr;
        std::vector<std::unique_ptr<Stmt>> body;
        if (src.kind == kQIterate) {
            Expr& call = *src.expr;
            std::vector<std::string> nn = QNames(q, first, 1);
            QItem it;
            it.names = nn;
            QStep st;
            st.op = "Iterate";
            st.call = &call;
            std::vector<std::unique_ptr<Stmt>> pre;
            auto next = QApply(*call.kids[2], it, st, pre);
            if (!pre.empty())
                FailAt("OS2164", *call.kids[2], "`Iterate`'s step takes the value without a type written: `(x) => x * 2`");
            QPipe(q, first, it, body, sink);
            auto loop = QStmt(StmtKind::For, at);
            loop->rangeVar = true;
            loop->init = QDecl(nn[0], std::move(call.kids[1]), nullptr, at);
            loop->step = QAssign(QName(nn[0], at), "=", std::move(next), at);
            loop->loop = QBlock(std::move(body), at);
            return loop;
        }
        if (reversed) {
            if (!(src.kind == kQList || src.kind == kQArray || src.kind == kQSlice))
                FailAt("OS2165", at, "`Reversed()` walks a List, an array or a slice from its end");
            if (!PlainPlace(at))
                FailAt("OS2165", at, "`Reversed()` reads the items by index: give this value a variable first");
            std::vector<std::string> nn = QNames(q, first, 1);
            const std::string r = QName("r");
            auto len = src.kind == kQList ? QCall(CloneExpr(&at), "Length", {}, at) : [&] {
                auto f = std::make_unique<Expr>(MakeNode(ExprKind::Field, at.line, at.col));
                f->text = "length";
                f->kids.push_back(CloneExpr(&at));
                return f;
            }();
            auto ix = std::make_unique<Expr>(MakeNode(ExprKind::Index, at.line, at.col));
            ix->kids.push_back(CloneExpr(&at));
            ix->kids.push_back(QBin("-", QName(r, at), MetaLiteral(ExprKind::Int, at, "1"), at));
            auto d = QDecl(nn[0], std::move(ix), nullptr, at);
            d->byRef = true;
            d->rangeVar = true;  // read only, as a foreach name is
            body.push_back(std::move(d));
            QItem it;
            it.names = nn;
            QPipe(q, first, it, body, sink);
            auto loop = QStmt(StmtKind::For, at);
            loop->init = QDecl(r, std::move(len), u64, at);
            loop->expr = QBin(">", QName(r, at), MetaLiteral(ExprKind::Int, at, "0"), at);
            loop->step = QStep1(r, "--", at);
            loop->loop = QBlock(std::move(body), at);
            src.expr->prechecked = false;
            return loop;
        }
        auto loop = QStmt(StmtKind::ForEach, at);
        QItem it;
        // `xs.Indexed()` first on a List, array or slice: the loop's own index
        const bool ownIndex = first < q.end && q.steps[first].op == "Indexed" &&
                              (src.kind == kQList || src.kind == kQArray || src.kind == kQSlice);
        if (src.kind == kQMap || ownIndex) {
            std::size_t stage = ownIndex ? first + 1 : first;
            it.names = QNames(q, stage, 2);
            loop->idxName = it.names[0];
            loop->idxLine = at.line;
            loop->idxCol = at.col;
            loop->name = it.names[1];
            if (ownIndex) ++first;
        } else {
            it.names = QNames(q, first, 1);
            loop->name = it.names[0];
        }
        QPipe(q, first, it, body, sink);
        loop->expr = std::move(*src.slot);
        loop->loop = QBlock(std::move(body), at);
        return loop;
    }
    // The names the final item should have (a foreach's), carried back through the steps that keep the item.
    static void QWant(QPlan& q, const std::vector<std::string>& fin) {
        q.want.assign(q.end + 1, {});
        q.want[q.end] = fin;
        for (std::size_t k = q.end; k-- > 0;) {
            const std::string& op = q.steps[k].op;
            const std::vector<std::string>& w = q.want[k + 1];
            if (op == "Keep" || op == "First" || op == "After" || op == "Reversed") q.want[k] = w;
            else if (op == "Indexed" && w.size() >= 2) q.want[k].assign(w.begin() + 1, w.end());
            else if (op == "Paired" && w.size() >= 2) q.want[k].assign(w.begin(), w.end() - 1);
        }
    }
    // `foreach (x in xs.Keep(..).Convert(..))`: the source's loop with the steps inside it and the body at the end.
    bool QueryLoop(Stmt& s) {
        if (s.expr->kind != ExprKind::Call) return false;
        QPlan q;
        Expr* srcE = nullptr;
        if (!QueryChain(*s.expr, q.steps, srcE)) return false;
        for (const QStep& st : q.steps)
            if (!QueryViewOp(st.op)) return false;  // a result (`xs.Keep(..).ToList()`) is a value: walked as one
        QSource src;
        if (!QuerySourceOf(*srcE, q.steps[0].written, src)) return false;
        src.slot = &q.steps[0].call->kids[0]->kids[0];
        if (s.byRef)
            Fail("OS2161", s.nameLine, s.nameCol, "a query's items are read: `foreach (ref ..)` changes the items of a "
                                                  "List, Map, array or slice in place");
        q.end = q.steps.size();
        std::vector<std::string> fin;
        if (!s.idxName.empty()) fin.push_back(s.idxName);
        fin.push_back(s.name);
        QWant(q, fin);
        const bool reversed = q.steps[0].op == "Reversed";
        if (reversed && q.steps[0].args() != 0)
            Fail("OS2005", q.steps[0].call->kids[0]->line, q.steps[0].call->kids[0]->col, "`Reversed` takes no arguments");
        const Expr at = MakeNode(ExprKind::Name, s.line, s.col);
        QSink sink = [&](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
            if (it.names != fin)
                Fail("OS2163", s.nameLine, s.nameCol,
                     "this query gives " + Plural(it.names.size(), "value") + " per turn, and the foreach names " +
                         std::to_string(fin.size()) +
                         (it.names.size() == 2 ? " (write `foreach (a, b in ..)`)" : " (an index comes from `.Indexed()`)"));
            out.push_back(std::move(s.loop));
        };
        std::vector<std::unique_ptr<Stmt>> all;
        auto loop = QLoop(q, src, sink, reversed, reversed ? 1 : 0);
        NameFrom(*loop, s);
        for (auto& p : q.pre) all.push_back(std::move(p));
        all.push_back(std::move(loop));
        auto block = QBlock(std::move(all), at);
        s = std::move(*block);
        Statement(s);
        return true;
    }
    const Type* CollectionOf(const char* name, std::vector<const Type*> args, int line, int col) {
        TypeRef r;
        r.name = name;
        r.line = line;
        r.col = col;
        for (const Type* a : args) r.args.push_back(TypeRefOf(a, line, col));
        return Resolve(r, ScopeOf("okay.collections"));
    }
    std::unique_ptr<Expr> NewOf(const Type* t, const Expr& at) {  // `T()`, a new empty List or Map
        auto c = std::make_unique<Expr>(MakeNode(ExprKind::Call, at.line, at.col));
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        auto callee = QName(P.structs[static_cast<std::size_t>(si.templ)].name, at);  // the prelude's List or Map
        for (const Type* a : si.targs) callee->typeArgs.push_back(TypeRefOf(a, at.line, at.col));
        c->kids.push_back(std::move(callee));
        return c;
    }
    // The item as one value (a tuple for a key and a value), a copy when the item is only lent and owns something.
    std::unique_ptr<Expr> QValue(const QItem& it, const Type* t, const Expr& at, bool own) {
        std::unique_ptr<Expr> v;
        if (it.names.size() == 1) {
            v = QName(it.names[0], at);
        } else {
            v = MetaLiteral(ExprKind::Tuple, at, "");
            for (const std::string& n : it.names) v->kids.push_back(QName(n, at));
        }
        if (own && !it.owned && NeedsCleanup(t)) v = QCall(std::move(v), "Copy", {}, at);
        return v;
    }
    // A query that ends in a result (`xs.Keep(..).Total()`): its loop sets the hidden variable that is the value.
    const Type* QueryValue(Expr& e) {
        QPlan q;
        Expr* srcE = nullptr;
        if (!QueryChain(e, q.steps, srcE)) return nullptr;
        for (std::size_t k = 0; k + 1 < q.steps.size(); ++k)
            if (!QueryViewOp(q.steps[k].op)) return nullptr;
        QSource src;
        if (!QuerySourceOf(*srcE, q.steps[0].written, src)) return nullptr;
        src.slot = &q.steps[0].call->kids[0]->kids[0];
        if (q.steps.size() == 1 && q.steps[0].op == "CountOf" && q.steps[0].args() == 0 &&
            (src.kind == kQList || src.kind == kQMap)) {  // `xs.Count()` of a List or Map is its Length() (design note 126)
            auto len = QCall(std::move(*src.slot), "Length", {}, *q.steps[0].call->kids[0]);
            Expr made = std::move(*len);
            e = std::move(made);
            return Check(e, nullptr);
        }
        const QStep last = q.steps.back();
        const Expr& at = *last.call->kids[0];
        if (QueryViewOp(last.op))
            Fail("OS2165", at.line, at.col, "a query view is walked where it is written: walk it with `foreach (x in ..)`, or "
                                            "end it with a result such as `.ToList()`, `.Total()` or `.CountOf()`");
        if (!fn)
            Fail("OS2165", at.line, at.col, "a query runs while the program runs: it cannot be the value of a module "
                                            "variable or a constant");
        q.end = q.steps.size() - 1;
        QWant(q, {});
        const bool reversed = q.steps[0].op == "Reversed";
        if (src.kind == kQIterate) {
            bool ends = last.op == "Any" || last.op == "All" || last.op == "FindFirst" || last.op == "IndexOf";
            for (std::size_t k = 0; k < q.end; ++k) ends = ends || q.steps[k].op == "First";
            if (!ends)
                Fail("OS2165", at.line, at.col, "`Iterate` never ends: take `.First(n)` of it (or end with Any, All, FindFirst "
                                                "or IndexOf, which stop at the first match)");
        }
        std::vector<const Type*> t = QTypes(q, src);
        const Type* item = t.size() == 1 ? t[0] : TupleType(t, at.line, at.col);
        const std::size_t n = last.args();
        auto need = [&](std::size_t a, std::size_t b) {
            if (n < a || n > b)
                Fail("OS2005", at.line, at.col, "`" + last.op + "` takes " + (a == b ? Plural(a, "argument") : std::to_string(a) +
                                                 " or " + Plural(b, "argument")) + ", got " + std::to_string(n));
        };
        const std::string& op = last.op;
        const Type* R = nullptr;
        const Type* keyT = nullptr;
        if (op == "Total") {
            need(0, 1);
            R = n == 0 ? item : QResultType(last.arg(0), t, last);
        } else if (op == "Combine") {
            need(2, 2);
            Expr& start = last.arg(0);
            const Type* want = IsAnyLiteral(start) && t.size() == 1 && (item->IsInt() || item->IsFloat()) ? item : nullptr;
            R = Check(start, want);
            start.prechecked = true;
            start.ty = R;
        } else if (op == "CountOf") {
            need(0, 1);
            R = u64;
        } else if (op == "Any" || op == "All") {
            need(1, 1);
            R = boolT;
        } else if (op == "FindFirst" || op == "Smallest" || op == "Largest") {
            need(op == "FindFirst" ? 1 : 0, op == "FindFirst" ? 1 : 0);
            R = OptionalOf(item, at.line, at.col);
        } else if (op == "SmallestBy" || op == "LargestBy") {
            need(1, 1);
            keyT = QResultType(last.arg(0), t, last);
            R = OptionalOf(item, at.line, at.col);
        } else if (op == "IndexOf") {
            need(1, 1);
            R = OptionalOf(u64, at.line, at.col);
        } else if (op == "ToList" || op == "Sorted" || op == "Unique") {
            need(0, 0);
            R = CollectionOf("List", {item}, at.line, at.col);
        } else if (op == "SortedBy") {
            need(1, 1);
            keyT = QResultType(last.arg(0), {item}, last);
            R = CollectionOf("List", {item}, at.line, at.col);
        } else if (op == "Grouped") {
            need(1, 1);
            keyT = QResultType(last.arg(0), t, last);
            R = CollectionOf("Map", {keyT, CollectionOf("List", {item}, at.line, at.col)}, at.line, at.col);
        } else if (op == "Joined") {
            need(1, 1);
            R = TextString();
        }
        if (R == voidT) FailAt("OS2165", at, "`" + op + "` needs a value from its function, which gives nothing");
        scopes.emplace_back();
        const std::string qv = "$query" + std::to_string(++queryCount_);
        const int v = NewVar(qv, R, e.line, false, e.col);
        MarkSet(v);
        std::vector<std::unique_ptr<Stmt>> init, post;
        auto stop = [&]() {
            std::vector<std::unique_ptr<Stmt>> b;
            b.push_back(QStmt(StmtKind::Break, at));
            return b;
        };
        QSink sink;
        if (op == "Total") {
            sink = [&](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                auto val = n == 0 ? QValue(it, item, at, false) : QApply(last.arg(0), it, last, out);
                out.push_back(QAssign(QName(qv, at), "+=", std::move(val), at));
            };
        } else if (op == "Combine") {
            init.push_back(QAssign(QName(qv, at), "=", std::move(last.call->kids[1]), at));
            sink = [&](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                out.push_back(QAssign(QName(qv, at), "=", QApply(last.arg(1), it, last, out, qv), at));
            };
        } else if (op == "CountOf") {
            sink = [&](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                if (n == 0) {
                    out.push_back(QStep1(qv, "++", at));
                    return;
                }
                std::vector<std::unique_ptr<Stmt>> then;
                then.push_back(QStep1(qv, "++", at));
                auto cond = QApply(last.arg(0), it, last, out);
                out.push_back(QIf(std::move(cond), std::move(then), {}, false, at));
            };
        } else if (op == "Any" || op == "All") {
            if (op == "All") init.push_back(QAssign(QName(qv, at), "=", QBool(true, at), at));
            sink = [&](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                auto cond = QApply(last.arg(0), it, last, out);
                if (op == "All") cond = QNot(std::move(cond), at);
                std::vector<std::unique_ptr<Stmt>> then;
                then.push_back(QAssign(QName(qv, at), "=", QBool(op == "Any", at), at));
                then.push_back(QStmt(StmtKind::Break, at));
                out.push_back(QIf(std::move(cond), std::move(then), {}, false, at));
            };
        } else if (op == "FindFirst") {
            sink = [&](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                auto cond = QApply(last.arg(0), it, last, out);
                std::vector<std::unique_ptr<Stmt>> then;
                then.push_back(QAssign(QName(qv, at), "=", QValue(it, item, at, true), at));
                then.push_back(QStmt(StmtKind::Break, at));
                out.push_back(QIf(std::move(cond), std::move(then), {}, false, at));
            };
        } else if (op == "IndexOf") {
            const std::string want = QName("want"), cnt = QName("n");
            init.push_back(QDecl(want, std::move(last.call->kids[1]), nullptr, at));
            init.push_back(QDecl(cnt, MetaLiteral(ExprKind::Int, at, "0"), u64, at));
            sink = [&, want, cnt](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                std::vector<std::unique_ptr<Stmt>> then;
                then.push_back(QAssign(QName(qv, at), "=", QName(cnt, at), at));
                then.push_back(QStmt(StmtKind::Break, at));
                out.push_back(QIf(QBin("==", QValue(it, item, at, false), QName(want, at), at), std::move(then), {}, false, at));
                out.push_back(QStep1(cnt, "++", at));
            };
        } else if (op == "Smallest" || op == "Largest" || op == "SmallestBy" || op == "LargestBy") {
            const bool by = op == "SmallestBy" || op == "LargestBy";
            const char* cmp = op == "Smallest" || op == "SmallestBy" ? "<" : ">";
            const std::string bestKey = QName("bestKey");
            if (by) init.push_back(QDecl(bestKey, QName("None", at), OptionalOf(keyT, at.line, at.col), at));
            sink = [&, by, cmp, bestKey](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                const std::string b = QName("best"), k = QName("key");
                const std::string holder = by ? bestKey : qv;
                if (by) {
                    auto kd = QDecl(k, QApply(last.arg(0), it, last, out), nullptr, at);
                    out.push_back(std::move(kd));
                }
                auto take = [&]() {
                    std::vector<std::unique_ptr<Stmt>> t2;
                    t2.push_back(QAssign(QName(qv, at), "=", QValue(it, item, at, true), at));
                    if (by) t2.push_back(QAssign(QName(bestKey, at), "=", QName(k, at), at));
                    return t2;
                };
                auto test = MetaLiteral(ExprKind::IsType, at, "");
                test->kids.push_back(QName(holder, at));
                auto pat = std::make_shared<Pattern>();
                pat->kind = Pattern::Kind::Variant;
                pat->name = "Has";
                pat->hasParens = true;
                pat->line = at.line;
                pat->col = at.col;
                Pattern bp;
                bp.kind = Pattern::Kind::Bind;
                bp.name = b;
                bp.line = at.line;
                bp.col = at.col;
                pat->subs.push_back(std::move(bp));
                test->pattern = pat;
                std::vector<std::unique_ptr<Stmt>> better;
                better.push_back(QIf(QBin(cmp, by ? QName(k, at) : QValue(it, item, at, false), QName(b, at), at), take(), {}, false, at));
                out.push_back(QIf(std::move(test), std::move(better), take(), true, at));
            };
        } else if (op == "ToList" || op == "Sorted" || op == "SortedBy") {
            sink = [&](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                std::vector<std::unique_ptr<Expr>> a;
                a.push_back(QValue(it, item, at, true));
                out.push_back(QExprStmt(QCall(QName(qv, at), "Push", std::move(a), at), at));
            };
            if (op == "Sorted") post.push_back(QExprStmt(QCall(QName(qv, at), "Sort", {}, at), at));
            if (op == "SortedBy") {
                // `$q.SortBy(($a, $b) => key($a) < key($b))`: a lambda of its own (SortBy makes a copy of the sort for it)
                QItem ia, ib;
                ia.names = {QName("a")};
                ib.names = {QName("b")};
                std::vector<std::unique_ptr<Stmt>> extra;
                auto ka = QApply(last.arg(0), ia, last, extra);
                auto kb = QApply(last.arg(0), ib, last, extra);
                if (!extra.empty()) FailAt("OS2164", last.arg(0), "`SortedBy`'s key takes the item without a type written: `(x) => x.score`");
                auto lam = MetaLiteral(ExprKind::Lambda, at, "");
                auto d = std::make_shared<FuncDecl>();
                d->name = "lambda";
                d->line = at.line;
                d->col = at.col;
                for (const std::string& pn : {ia.names[0], ib.names[0]}) {
                    Param p;
                    p.name = pn;
                    p.line = at.line;
                    p.col = at.col;
                    d->params.push_back(std::move(p));
                }
                d->body = QStmt(StmtKind::Block, at);
                auto ret = QStmt(StmtKind::Return, at);
                ret->op = "=>";
                ret->expr = QBin("<", std::move(ka), std::move(kb), at);
                d->body->body.push_back(std::move(ret));
                lam->lambda = d;
                std::vector<std::unique_ptr<Expr>> a;
                a.push_back(std::move(lam));
                post.push_back(QExprStmt(QCall(QName(qv, at), "SortBy", std::move(a), at), at));
            }
        } else if (op == "Unique") {
            const std::string seen = QName("seen");
            const Type* mt = CollectionOf("Map", {item, boolT}, at.line, at.col);
            init.push_back(QDecl(seen, NewOf(mt, at), mt, at));
            sink = [&, seen](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                std::vector<std::unique_ptr<Expr>> h, sv, pv;
                h.push_back(QValue(it, item, at, false));
                auto key = QValue(it, item, at, false);
                if (NeedsCleanup(item)) key = QCall(std::move(key), "Copy", {}, at);
                sv.push_back(std::move(key));
                sv.push_back(QBool(true, at));
                pv.push_back(QValue(it, item, at, true));
                std::vector<std::unique_ptr<Stmt>> then;
                then.push_back(QExprStmt(QCall(QName(seen, at), "Set", std::move(sv), at), at));
                then.push_back(QExprStmt(QCall(QName(qv, at), "Push", std::move(pv), at), at));
                out.push_back(QIf(QNot(QCall(QName(seen, at), "Has", std::move(h), at), at), std::move(then), {}, false, at));
            };
        } else if (op == "Grouped") {
            const Type* lt = CollectionOf("List", {item}, at.line, at.col);
            sink = [&, lt](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                const std::string k = QName("key");
                out.push_back(QDecl(k, QApply(last.arg(0), it, last, out), nullptr, at));
                std::vector<std::unique_ptr<Expr>> h, sv, av, pv;
                h.push_back(QName(k, at));
                auto key = QName(k, at);
                std::unique_ptr<Expr> setKey = NeedsCleanup(keyT) ? QCall(std::move(key), "Copy", {}, at) : std::move(key);
                sv.push_back(std::move(setKey));
                sv.push_back(NewOf(lt, at));
                std::vector<std::unique_ptr<Stmt>> then;
                then.push_back(QExprStmt(QCall(QName(qv, at), "Set", std::move(sv), at), at));
                out.push_back(QIf(QNot(QCall(QName(qv, at), "Has", std::move(h), at), at), std::move(then), {}, false, at));
                av.push_back(QName(k, at));
                pv.push_back(QValue(it, item, at, true));
                out.push_back(QExprStmt(QCall(QCall(QName(qv, at), "At", std::move(av), at), "Push", std::move(pv), at), at));
            };
        } else if (op == "Joined") {
            const std::string sep = QName("sep"), more = QName("more");
            init.push_back(QDecl(sep, std::move(last.call->kids[1]), strT, at));
            init.push_back(QDecl(more, QBool(false, at), boolT, at));
            sink = [&, sep, more](std::vector<std::unique_ptr<Stmt>>& out, const QItem& it) {
                std::vector<std::unique_ptr<Expr>> sa, ia;
                sa.push_back(QName(sep, at));
                std::vector<std::unique_ptr<Stmt>> then;
                then.push_back(QExprStmt(QCall(QName(qv, at), "Append", std::move(sa), at), at));
                out.push_back(QIf(QName(more, at), std::move(then), {}, false, at));
                out.push_back(QAssign(QName(more, at), "=", QBool(true, at), at));
                auto hole = MetaLiteral(ExprKind::Interp, at, "");
                hole->kids.push_back(QValue(it, item, at, false));
                hole->fieldNames = {"", ""};
                hole->marks.push_back(FormatMarks{});
                ia.push_back(std::move(hole));
                out.push_back(QExprStmt(QCall(QName(qv, at), "Append", std::move(ia), at), at));
            };
        }
        std::vector<std::unique_ptr<Stmt>> all;
        auto loop = QLoop(q, src, sink, reversed, reversed ? 1 : 0);
        for (auto& x : init) all.push_back(std::move(x));
        for (auto& x : q.pre) all.push_back(std::move(x));
        all.push_back(std::move(loop));
        for (auto& x : post) all.push_back(std::move(x));
        auto block = QBlock(std::move(all), at);
        Statement(*block);
        scopes.pop_back();
        e.kind = ExprKind::Query;
        e.stmt = std::shared_ptr<Stmt>(std::move(block));
        e.var = v;
        e.kids.clear();
        return R;
    }
    // Round E6: 1 for okay.collections' List<T>, 2 for its Map<K, V>, else 0; and their type arguments.
    bool IsMapStruct(int structId) const {
        const StructInfo& si = P.structs[static_cast<std::size_t>(structId)];
        return si.templ >= 0 && si.module == "okay.collections" && P.structs[static_cast<std::size_t>(si.templ)].name == "Map";
    }
    int CollectionKind(const Type* t) const {
        if (!t || t->kind != Type::Kind::Struct || t->isClass) return 0;
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        if (si.templ < 0 || si.module != "okay.collections") return 0;
        const std::string& n = P.structs[static_cast<std::size_t>(si.templ)].name;
        return n == "List" ? 1 : n == "Map" ? 2 : 0;
    }
    const Type* CollectionArg(const Type* t, std::size_t i) const {
        return P.structs[static_cast<std::size_t>(t->structId)].targs[i];
    }
    // Design note 126 (one language with the script VM, roadmap point 5): `[a, b]` where a List<T> is wanted, and the
    // map literal `{k: v, ..}` (a Map<K, V> where one is wanted; anywhere else K and V are the first entry's types).
    // Written out as the code a person writes: a new List (room for every item, once) with each item pushed in order,
    // or a new Map with each entry set in order (a key written twice keeps its last value, as Set does), in a hidden
    // variable that is the value (a Query node, as a query's result is). Each item is checked against T (or K and V)
    // where it is pushed, so a wrong one is named at its own line and column.
    const Type* CollectionLiteral(Expr& e, const Type* want) {
        const bool isMap = e.op == ":";
        if (isMap) {
            for (std::size_t i = 0; i < e.kids.size(); i += 2) {
                const Expr& k = *e.kids[i];
                if (k.kind == ExprKind::Name && !k.parens && k.qual.empty())
                    FailAt("OS2002", k, "a map key that is a bare name is text in the script VM and a variable here: write "
                                        "it in quotes (\"" + k.text + "\"), or in parentheses (`(" + k.text + ")`) for the "
                                        "variable's value");
            }
            if (CollectionKind(want) != 2) {
                if (want) FailAt("OS2002", e, "expected " + want->name + ", found a map literal");
                if (e.kids.empty())
                    FailAt("OS2002", e, "an empty map literal needs its type: `Map<string_view, int> m = {}`");
                const Type* kt = Check(*e.kids[0], nullptr);
                const Type* vt = Check(*e.kids[1], nullptr);
                if (kt == voidT) FailAt("OS2002", *e.kids[0], "expected a value, found void");
                if (vt == voidT) FailAt("OS2002", *e.kids[1], "expected a value, found void");
                e.kids[0]->prechecked = e.kids[1]->prechecked = true;
                e.kids[0]->ty = kt;
                e.kids[1]->ty = vt;
                want = CollectionOf("Map", {kt, vt}, e.line, e.col);
            }
        }
        if (!fn)
            FailAt("OS2165", e, std::string("a ") + (isMap ? "map" : "List") + " literal is made while the program runs: it "
                                "cannot be the value of a module variable or a constant");
        const Expr at = MakeNode(ExprKind::Name, e.line, e.col);
        scopes.emplace_back();
        const std::string lv = "$literal" + std::to_string(++queryCount_);
        const int v = NewVar(lv, want, e.line, false, e.col);
        MarkSet(v);  // a List or Map of all zeros is an empty one
        std::vector<std::unique_ptr<Stmt>> all;
        if (!isMap && !e.kids.empty()) {
            std::vector<std::unique_ptr<Expr>> n;
            n.push_back(MetaLiteral(ExprKind::Int, at, std::to_string(e.kids.size())));
            all.push_back(QExprStmt(QCall(QName(lv, at), "Reserve", std::move(n), at), at));
        }
        // text written in quotes where the items are `string`s is made one (`string("a")`), as the script VM's text is
        auto item = [&](std::unique_ptr<Expr> x, const Type* t) {
            if (x->kind != ExprKind::Str || !IsTextString(t)) return x;
            auto c = std::make_unique<Expr>(MakeNode(ExprKind::Call, x->line, x->col));
            c->kids.push_back(QName("string", *x));
            c->kids.push_back(std::move(x));
            return c;
        };
        for (std::size_t i = 0; i < e.kids.size(); i += isMap ? 2 : 1) {
            std::vector<std::unique_ptr<Expr>> a;
            a.push_back(item(std::move(e.kids[i]), CollectionArg(want, 0)));
            if (isMap) a.push_back(item(std::move(e.kids[i + 1]), CollectionArg(want, 1)));
            const Expr item = MakeNode(ExprKind::Name, a[0]->line, a[0]->col);
            all.push_back(QExprStmt(QCall(QName(lv, item), isMap ? "Set" : "Push", std::move(a), item), item));
        }
        auto block = QBlock(std::move(all), at);
        Statement(*block);
        scopes.pop_back();
        e.kind = ExprKind::Query;
        e.op.clear();
        e.stmt = std::shared_ptr<Stmt>(std::move(block));
        e.var = v;
        e.kids.clear();
        return want;
    }
    // `foreach (x in walk)` where walk is a struct with `Next(ref this) -> T?` (round E5: okay.text's Pieces, what Split
    // and Lines give): `{ var $walk = walk  while ($walk.Next() is Has(x)) body }`.
    void ForEachNext(Stmt& s, const Type* ct) {
        const StructInfo& si = P.structs[static_cast<std::size_t>(ct->structId)];
        const FuncInfo& g = P.funcs[static_cast<std::size_t>(si.methods.at("Next"))];
        if (!g.result || g.result->kind != Type::Kind::Enum ||
            P.enums[static_cast<std::size_t>(g.result->enumId)].name.compare(0, 9, "Optional<") != 0)
            FailAt("OS2012", *s.expr, "`foreach` walks a " + si.name + " with its Next(), which gives " +
                                          (g.result ? g.result->name : std::string("nothing")) + ": it must give a `T?`");
        if (!s.idxName.empty())
            Fail("OS2012", s.idxLine, s.idxCol, "`foreach` with an index walks arrays, slices and text; count the items of a " +
                                                    si.name + " yourself");
        const std::string walk = "$walk" + std::to_string(++interpCount_);
        auto decl = std::make_unique<Stmt>();
        decl->kind = StmtKind::VarDecl;
        decl->line = s.line;
        decl->col = s.col;
        decl->name = walk;
        decl->nameLine = s.line;
        decl->nameCol = s.col;
        s.expr->prechecked = true;
        s.expr->ty = ct;
        decl->expr = std::move(s.expr);
        auto loop = std::make_unique<Stmt>();
        loop->kind = StmtKind::While;
        loop->line = s.line;
        loop->col = s.col;
        loop->expr = std::make_unique<Expr>(MakeNode(ExprKind::IsType, s.line, s.col));
        auto next = std::make_unique<Expr>(MakeNode(ExprKind::Call, s.line, s.col));
        ToMethodCall(*next, std::make_unique<Expr>(MakeNode(ExprKind::Name, s.line, s.col)), "Next", {});
        next->kids[0]->kids[0]->text = walk;
        loop->expr->kids.push_back(std::move(next));
        auto pat = std::make_shared<Pattern>();
        pat->kind = Pattern::Kind::Variant;
        pat->name = "Has";
        pat->hasParens = true;
        pat->line = s.nameLine;
        pat->col = s.nameCol;
        Pattern item;
        item.kind = Pattern::Kind::Bind;
        item.name = s.name;
        item.line = s.nameLine;
        item.col = s.nameCol;
        pat->subs.push_back(std::move(item));
        loop->expr->pattern = pat;
        loop->loop = std::move(s.loop);
        NameFrom(*loop, s);
        s.label.clear();
        s.kind = StmtKind::Block;
        s.body.clear();
        s.body.push_back(std::move(decl));
        s.body.push_back(std::move(loop));
        Statement(s);
    }

    // ---- interpolation (round E5, X7; design note 69): $"text {hole} text {hole:marks}"
    // okay.text's string (the type an interpolated string is).
    const Type* textString_ = nullptr;
    bool IsTextString(const Type* t) const {
        return t && t->kind == Type::Kind::Struct && P.structs[static_cast<std::size_t>(t->structId)].name == "string" &&
               P.structs[static_cast<std::size_t>(t->structId)].module == "okay.text";
    }
    const Type* TextString() {
        if (!textString_)
            for (const StructInfo& si : P.structs)
                if (si.name == "string" && si.module == "okay.text" && si.type) textString_ = si.type;
        if (!textString_) Fail("OS2001", 1, 1, "okay.text's string is missing from this build");
        return textString_;
    }
    int interpCount_ = 0;
    // A place that can be named again with no work and no change: a name, or fields of one (`line`, `this.out`).
    static bool PlainPlace(const Expr& e) {
        if (e.kind == ExprKind::Name) return e.builtin == 0 && e.kids.empty();
        return e.kind == ExprKind::Field && !e.kids.empty() && e.kids[0] && PlainPlace(*e.kids[0]);
    }
    // `s.Append($"..")` as a statement, s a string in a plain place: the pieces are appended to s one by one, the code a
    // person writes by hand (no string in between).
    // `m[k] = v` on an okay.collections Map (design note 215): `m.Set(k, v)`, which adds the key when it is missing
    // (it panicked: `At` gives a place only for a key that is there), as the script VM does; one statement, the same
    // lookup. Only a plain `=`: `m[k] += 1` changes a value that must be there, as before.
    bool MapIndexSet(Stmt& s) {
        if (s.kind != StmtKind::Assign || s.op != "=" || !s.target || s.target->kind != ExprKind::Index || !fn) return false;
        Expr& target = *s.target;
        std::unique_ptr<Expr> probe = CloneExpr(target.kids[0].get());
        if (CollectionKind(Check(*probe, nullptr)) != 2) return false;
        std::vector<std::unique_ptr<Expr>> args;
        args.push_back(std::move(target.kids[1]));
        args.push_back(std::move(s.expr));
        auto call = std::make_unique<Expr>(MakeNode(ExprKind::Call, s.line, s.col));
        ToMethodCall(*call, std::move(target.kids[0]), "Set", std::move(args));
        s.kind = StmtKind::ExprStmt;
        s.target.reset();
        s.op.clear();
        s.expr = std::move(call);
        Statement(s);
        return true;
    }
    bool InterpAppendStmt(Stmt& s) {
        Expr& c = *s.expr;
        if (c.kind != ExprKind::Call || c.kids.size() != 2 || c.tryKind || c.spawn || c.kids[0]->kind != ExprKind::Field ||
            c.kids[0]->text != "Append" || c.kids[1]->kind != ExprKind::Interp || c.kids[1]->refArg || c.kids[1]->ownArg ||
            !PlainPlace(*c.kids[0]->kids[0]) || !fn)
            return false;
        std::unique_ptr<Expr> probe = CloneExpr(c.kids[0]->kids[0].get());
        if (!IsTextString(Check(*probe, nullptr))) return false;
        std::unique_ptr<Expr> target = std::move(c.kids[0]->kids[0]);
        std::unique_ptr<Stmt> block = InterpAppends(*c.kids[1], *target);
        s.kind = StmtKind::Block;
        s.body = std::move(block->body);
        s.expr.reset();
        return true;
    }
    // $".." as a value: a new string (the hidden variable e.var, which the appends in e.stmt fill).
    const Type* InterpValue(Expr& e) {
        if (!fn)
            FailAt("OS2154", e, "an interpolated string is made while the program runs: it cannot be a module variable's "
                                "or a constant's value");
        const Type* st = TextString();
        scopes.emplace_back();
        int v = NewVar("$text" + std::to_string(++interpCount_), st, e.line, false, e.col);
        MarkSet(v);
        auto target = MetaLiteral(ExprKind::Name, e, fn->vars[static_cast<std::size_t>(v)].name);
        std::unique_ptr<Stmt> body = InterpAppends(e, *target);
        scopes.pop_back();
        e.stmt = std::shared_ptr<Stmt>(std::move(body));
        e.var = v;
        e.kids.clear();
        return st;
    }
    // `recv.method(args)` as a statement.
    static std::unique_ptr<Stmt> MethodStmt(std::unique_ptr<Expr> recv, const std::string& method,
                                            std::vector<std::unique_ptr<Expr>> args, const Expr& at) {
        auto st = std::make_unique<Stmt>();
        st->kind = StmtKind::ExprStmt;
        st->line = at.line;
        st->col = at.col;
        st->expr = std::make_unique<Expr>(MakeNode(ExprKind::Call, at.line, at.col));
        ToMethodCall(*st->expr, std::move(recv), method, std::move(args));
        return st;
    }
    static std::unique_ptr<Expr> CastTo(std::unique_ptr<Expr> v, const std::string& type) {
        auto c = MetaLiteral(ExprKind::Cast, *v, "");
        c->type = std::make_unique<TypeRef>();
        c->type->name = type;
        c->type->line = v->line;
        c->type->col = v->col;
        c->kids.push_back(std::move(v));
        return c;
    }
    // The statements that append the pieces of `in` to `target` (a plain place, named again for each piece), each
    // checked when it is made, so a hole sees what the pieces before it did.
    std::unique_ptr<Stmt> InterpAppends(Expr& in, const Expr& target) {
        auto block = std::make_unique<Stmt>();
        block->kind = StmtKind::Block;
        block->line = in.line;
        block->col = in.col;
        scopes.emplace_back();
        auto add = [&](std::unique_ptr<Stmt> st) {
            Statement(*st);
            block->body.push_back(std::move(st));
        };
        auto to = [&]() { return CloneExpr(&target); };
        auto args = [](std::unique_ptr<Expr> a, std::unique_ptr<Expr> b = nullptr, std::unique_ptr<Expr> c = nullptr,
                       std::unique_ptr<Expr> d = nullptr) {
            std::vector<std::unique_ptr<Expr>> v;
            for (auto* x : {&a, &b, &c, &d})
                if (*x) v.push_back(std::move(*x));
            return v;
        };
        const std::size_t holes = in.kids.size();
        for (std::size_t i = 0; i <= holes; ++i) {
            const std::string& text = in.fieldNames[i];
            if (text.size() == 1) {  // one byte: PushByte, as a person writes it
                add(MethodStmt(to(), "PushByte", args(MetaNumber(in, static_cast<unsigned char>(text[0]))), in));
            } else if (!text.empty()) {
                add(MethodStmt(to(), "Append", args(MetaLiteral(ExprKind::Str, in, text)), in));
            }
            if (i == holes) break;
            std::unique_ptr<Expr> x = std::move(in.kids[i]);
            const FormatMarks m = in.marks[i];
            const Type* lit = nullptr;  // a whole-number literal: int, or long, or unsigned long, the first it fits
            if (IsLiteralConst(*x)) {
                i128 v = Eval(*x, i64);
                lit = Fits(v, i32) ? i32 : Fits(v, i64) ? i64 : u64;
            }
            const Type* t = Check(*x, lit);
            x->ty = t;
            x->prechecked = true;
            const bool num = t->IsInt() || t->IsFloat();
            const bool generic = t->kind == Type::Kind::Iface || t->kind == Type::Kind::Param;
            const std::string shown = "`{" + std::string(x->kind == ExprKind::Name ? x->text : "..") + "}`";
            if (t == voidT) FailAt("OS2150", *x, shown + " gives no value (void): a hole holds a value to write");
            if (!generic && !HasText(t) && !IsTextString(t))
                FailAt("OS2150", *x, shown + " is " + A(t->name) + ", which has no text form: a hole takes numbers, bool, char, "
                                     "string_view, string, enums, arrays of those and types with Text (list `Text` on a "
                                     "struct to have its text made from its fields)");
            if (m.hex && !t->IsInt())
                FailAt("OS2152", *x, "`" + std::string(1, m.hex) + "` writes a whole number in hex, and " + shown + " is " + A(t->name));
            if (m.decimals >= 0 && !t->IsFloat())
                FailAt("OS2152", *x, "`." + std::to_string(m.decimals) + "` sets the digits after the point of a float or "
                                     "double, and " + shown + " is " + A(t->name));
            if ((m.plus || m.zero) && !num)
                FailAt("OS2152", *x, std::string(m.plus ? "`+`" : "`0`") + " is for numbers, and " + shown + " is " + A(t->name));
            const unsigned marks = (m.plus ? 1u : 0u) | (m.zero ? 2u : 0u) | (t == f32T ? 4u : 0u);
            if (m.hex) {
                static const char* kUnsigned[] = {"unsigned char", "unsigned short", "unsigned int", "unsigned long"};
                std::unique_ptr<Expr> v = std::move(x);
                if (t->isSigned) {  // the bits of the number at its own width
                    int w = t->size == 1 ? 0 : t->size == 2 ? 1 : t->size == 4 ? 2 : 3;
                    v = CastTo(std::move(v), kUnsigned[w]);
                }
                if (t != u64) v = CastTo(std::move(v), "unsigned long");
                auto upper = MetaLiteral(ExprKind::Bool, in, "");
                upper->boolValue = m.hex == 'X';
                add(MethodStmt(to(), "AppendHex", args(std::move(v), MetaNumber(in, m.width), std::move(upper)), in));
            } else if (num && (m.plus || m.zero || m.width || m.decimals >= 0)) {
                if (t->IsFloat() && !m.plus && !m.zero && !m.width) {
                    add(MethodStmt(to(), "AppendFixed", args(t == f64T ? std::move(x) : CastTo(std::move(x), "double"),
                                                             MetaNumber(in, m.decimals)), in));
                } else if (t->IsFloat()) {
                    add(MethodStmt(to(), "AppendDoubleMarked",
                                   args(t == f64T ? std::move(x) : CastTo(std::move(x), "double"), MetaNumber(in, m.decimals),
                                        MetaNumber(in, m.width), MetaNumber(in, marks)), in));
                } else if (t->isSigned) {
                    add(MethodStmt(to(), "AppendLongMarked", args(t == i64 ? std::move(x) : CastTo(std::move(x), "long"),
                                                                  MetaNumber(in, m.width), MetaNumber(in, marks)), in));
                } else {
                    add(MethodStmt(to(), "AppendUnsignedMarked", args(t == u64 ? std::move(x) : CastTo(std::move(x), "unsigned long"),
                                                                      MetaNumber(in, m.width), MetaNumber(in, marks)), in));
                }
            } else {
                std::string at;
                if (m.width) {  // any text, right-aligned to the width: where it starts, then spaces before it
                    at = "$at" + std::to_string(++interpCount_);
                    auto decl = std::make_unique<Stmt>();
                    decl->kind = StmtKind::VarDecl;
                    decl->line = in.line;
                    decl->col = in.col;
                    decl->name = at;
                    decl->nameLine = in.line;
                    decl->nameCol = in.col;
                    decl->declType = std::make_unique<TypeRef>();
                    decl->declType->name = "unsigned long";
                    decl->expr = std::make_unique<Expr>(MakeNode(ExprKind::Call, in.line, in.col));
                    ToMethodCall(*decl->expr, to(), "Length", {});
                    add(std::move(decl));
                }
                if (IsTextString(t)) {  // a string: its bytes, as `out.Append(s.AsStr())`
                    auto view = std::make_unique<Expr>(MakeNode(ExprKind::Call, x->line, x->col));
                    ToMethodCall(*view, std::move(x), "AsStr", {});
                    add(MethodStmt(to(), "Append", args(std::move(view)), in));
                } else {
                    auto out = to();
                    out->refArg = true;
                    add(MethodStmt(std::move(x), "AppendText", args(std::move(out)), in));
                }
                if (m.width)
                    add(MethodStmt(to(), "PadStart", args(MetaLiteral(ExprKind::Name, in, at), MetaNumber(in, m.width)), in));
            }
        }
        scopes.pop_back();
        in.kids.clear();
        return block;
    }

    // `x.Method(args)` on a value that is not a struct with that method: the receiver, moved out of the callee.
    static std::unique_ptr<Expr> TakeReceiver(Expr& e) {
        std::unique_ptr<Expr> r = std::move(e.kids[0]->kids[0]);
        r->prechecked = true;  // checked already (Call looked at it to see its type)
        return r;
    }
    static bool IsArrayValue(const Type* t) { return t->kind == Type::Kind::Array && !t->simd; }
    bool HasText(const Type* t) {
        if (t->IsInt() || t->IsFloat() || t->IsChar() || t == boolT || t == strT || t->kind == Type::Kind::Enum) return true;
        if (IsArrayValue(t)) return HasText(t->elem);
        if (t->kind == Type::Kind::Struct) return P.structs[static_cast<std::size_t>(t->structId)].methods.count("AppendText") != 0;
        return false;
    }
    // A plain enum whose cases are numbered 0, 1, 2 ... in order (the ones an array can be indexed by, `T[E]`).
    bool CountsFromZero(const EnumInfo& en) const {
        if (en.type->payload) return false;
        for (std::size_t i = 0; i < en.variants.size(); ++i)
            if (en.variants[i].value != static_cast<i128>(i)) return false;
        return true;
    }
    // `e.Name()`: `match (e) { A => "A" ... }`, the case's name (a jump table or a few compares, as a hand-written match).
    const Type* CaseName(Expr& e, std::unique_ptr<Expr> value, const EnumInfo& en) {
        Expr m;
        m.kind = ExprKind::MatchExpr;
        m.line = e.line;
        m.col = e.col;
        auto st = std::make_shared<Stmt>();
        st->kind = StmtKind::Match;
        st->line = e.line;
        st->col = e.col;
        m.kids.push_back(std::move(value));
        for (const VariantInfo& vi : en.variants) {
            MatchArm arm;
            arm.line = e.line;
            arm.col = e.col;
            arm.pattern.kind = Pattern::Kind::Variant;
            arm.pattern.name = vi.name;
            arm.pattern.line = e.line;
            arm.pattern.col = e.col;
            arm.pattern.hasParens = !vi.fields.empty();
            arm.pattern.subs.resize(vi.fields.size());
            for (Pattern& sp : arm.pattern.subs) {
                sp.line = e.line;
                sp.col = e.col;
            }
            st->arms.push_back(std::move(arm));
            m.kids.push_back(MetaLiteral(ExprKind::Str, e, vi.name));
        }
        m.stmt = std::move(st);
        e = std::move(m);
        return CheckInner(e, strT);
    }
    // x.Hash(), x.Compare(y), x.Copy(), x.AppendText(ref out) and e.Name() where x is not a struct that has the method
    // (or is a struct without cleanup, for Copy): null when `member` is none of these for bt.
    const Type* ValueMethod(Expr& e, const std::string& member, const Type* bt) {
        Expr& callee = *e.kids[0];
        const std::size_t nargs = e.kids.size() - 1;
        const bool isStruct = bt->kind == Type::Kind::Struct;
        if (isStruct) {
            const StructInfo& si = P.structs[static_cast<std::size_t>(bt->structId)];
            auto m = si.methods.find(member);
            // Copying's made Copy of a struct that owns nothing is a plain copy: the value itself, as by hand
            const bool madeCopy = member == "Copy" && m != si.methods.end() &&
                                  P.funcs[static_cast<std::size_t>(m->second)].defaultOf >= 0 &&
                                  P.ifaces[static_cast<std::size_t>(P.funcs[static_cast<std::size_t>(m->second)].defaultOf)].name == "Copying" &&
                                  P.ifaces[static_cast<std::size_t>(P.funcs[static_cast<std::size_t>(m->second)].defaultOf)].module == "okay.core";
            if (m != si.methods.end() && !(madeCopy && !NeedsCleanup(bt) && !bt->isClass)) return nullptr;
        }
        const bool payload = bt->kind == Type::Kind::Enum && bt->payload;
        const bool plainEnum = bt->IsPlainEnum();
        if (member == "Copy" && nargs == 0) {
            if (!NeedsCleanup(bt) && !bt->isClass) {  // a copy is the value itself (it owns nothing)
                std::unique_ptr<Expr> v = TakeReceiver(e);
                e = std::move(*v);
                return e.ty;
            }
            if (payload) {
                std::vector<std::unique_ptr<Expr>> a;
                a.push_back(TakeReceiver(e));
                return CoreCall(e, "EnumCopy", std::move(a));
            }
            return nullptr;
        }
        if (isStruct) return nullptr;
        if (member == "Name" && nargs == 0 && bt->kind == Type::Kind::Enum) {
            return CaseName(e, TakeReceiver(e), P.enums[static_cast<std::size_t>(bt->enumId)]);
        }
        if (member == "Hash" && nargs == 0) {
            std::vector<std::unique_ptr<Expr>> a;
            if (IsArrayValue(bt) || payload) {
                a.push_back(TakeReceiver(e));
                return CoreCall(e, IsArrayValue(bt) ? "SliceHash" : "EnumHash", std::move(a));
            }
            if (bt->IsFloat()) {  // its bits (0.0 and -0.0 alike), okay.hash's HashF32 / HashF64
                a.push_back(TakeReceiver(e));
                return CoreCall(e, bt == f32T ? "HashF32" : "HashF64", std::move(a), "okay.hash");
            }
            if (!bt->IsInt() && bt != boolT && !bt->IsChar() && !plainEnum && bt != strT) return nullptr;
            const char* fname = bt == strT ? "HashStr" : "HashU64";
            int f = FindNamed(fname, ScopeOf("okay.hash"), kFindFunc, callee.line, callee.col);
            if (f < 0) Fail("OS2001", callee.line, callee.col, std::string("okay.hash has no ") + fname);
            Consume(*callee.kids[0], false);
            std::unique_ptr<Expr> v = TakeReceiver(e);
            e.kids.resize(1);
            e.kids.push_back(std::move(v));
            e.builtin = kHash;
            e.callee = f;
            return u64;
        }
        if (member == "Compare" && nargs == 1) {
            if (bt->kind == Type::Kind::Enum || IsArrayValue(bt)) {
                std::vector<std::unique_ptr<Expr>> a;
                a.push_back(TakeReceiver(e));
                a.push_back(std::move(e.kids[1]));
                return CoreCall(e, IsArrayValue(bt) ? "SliceCompare" : "EnumCompare", std::move(a));
            }
            if (bt == boolT || plainEnum) {  // false before true; a plain enum by its numbers
                Require(*e.kids[1], Check(*e.kids[1], bt), bt);
                e.builtin = kValueCompare;
                return i32;
            }
            return nullptr;
        }
        if (member == "AppendText" && nargs == 1) {
            Expr& out = *e.kids[1];
            if (!out.refArg) FailAt("OS2048", out, "AppendText changes the string it writes into: write `ref " + out.text + "`");
            if (bt->kind == Type::Kind::Enum || IsArrayValue(bt)) {
                std::vector<std::unique_ptr<Expr>> a;
                a.push_back(TakeReceiver(e));
                a.push_back(std::move(e.kids[1]));
                return CoreCall(e, IsArrayValue(bt) ? "SliceText" : "EnumText", std::move(a));
            }
            const char* method = nullptr;
            const Type* as = nullptr;
            if (bt->IsInt()) {
                method = bt->isSigned ? "AppendI64" : "AppendU64";
                as = bt->isSigned ? i64 : u64;
            } else if (bt == f64T) method = "AppendF64";
            else if (bt == f32T) method = "AppendF32";
            else if (bt == strT || bt == boolT) method = "Append";
            else if (bt->IsChar()) method = "Push";
            else return nullptr;
            std::unique_ptr<Expr> v = TakeReceiver(e);
            std::unique_ptr<Expr> target = std::move(e.kids[1]);
            target->refArg = false;
            if (as && bt != as) {
                auto c = MetaLiteral(ExprKind::Cast, *v, "");
                c->type = std::make_unique<TypeRef>();
                c->type->name = as->name;
                c->type->line = v->line;
                c->type->col = v->col;
                c->kids.push_back(std::move(v));
                v = std::move(c);
            } else if (bt == boolT) {  // the words true and false, as print writes them
                auto c = MetaLiteral(ExprKind::IfExpr, *v, "");
                c->kids.push_back(std::move(v));
                c->kids.push_back(MetaLiteral(ExprKind::Str, *c, "true"));
                c->kids.push_back(MetaLiteral(ExprKind::Str, *c, "false"));
                v = std::move(c);
            }
            auto field = MetaLiteral(ExprKind::Field, e, method);
            field->kids.push_back(std::move(target));
            e.kids.clear();
            e.kids.push_back(std::move(field));
            e.kids.push_back(std::move(v));
            return Call(e);
        }
        return nullptr;
    }
    // `a == b` and `a != b` on arrays and on enums with data: okay.core's SliceEquals / EnumEquals, value by value.
    const Type* ValueEquality(Expr& e, const Type* lt) {
        const bool ne = e.op == "!=";
        std::vector<std::unique_ptr<Expr>> a;
        a.push_back(std::move(e.kids[0]));
        a.push_back(std::move(e.kids[1]));
        Expr call;
        call.line = e.line;
        call.col = e.col;
        const Type* t = CoreCall(call, IsArrayValue(lt) ? "SliceEquals" : "EnumEquals", std::move(a));
        call.ty = t;
        if (!ne) {
            e = std::move(call);
            return t;
        }
        Expr no;
        no.kind = ExprKind::Unary;
        no.op = "!";
        no.line = e.line;
        no.col = e.col;
        no.kids.push_back(std::make_unique<Expr>(std::move(call)));
        no.kids[0]->prechecked = true;
        e = std::move(no);
        return CheckInner(e, boolT);
    }

    // -- enums (X15): E.Count, E.Cases(), E.FromValue(n); `T[E]` arrays
    // `E.Count` (Field) or `E.Cases()` / `E.FromValue(n)` (Call) where E names a plain enum with no such case: null when
    // `member` is a case or none of these.
    const Type* EnumMember(Expr& e, EnumInfo& en, const Type* want, bool call) {
        Expr& field = call ? *e.kids[0] : e;
        const std::string member = field.text;
        if (en.isGeneric || VariantIndex(en, member) >= 0) return nullptr;
        if (member != "Count" && member != "Cases" && member != "FromValue") return nullptr;
        LayoutEnum(en.type->enumId);
        if (member == "Count") {
            if (call) Fail("OS2005", field.line, field.col, "`" + en.name + ".Count` is a constant: write it without ( )");
            e = std::move(*MetaNumber(e, static_cast<i128>(en.variants.size())));
            return Check(e, want && want->IsInt() ? want : u64);
        }
        if (!call) Fail("OS2002", field.line, field.col, "`" + en.name + "." + member + "` is called: write " + en.name + "." + member +
                                                         (member == "Cases" ? "()" : "(n)"));
        if (en.type->payload)
            Fail("OS2134", field.line, field.col, "`" + en.name + "." + member + "` is for a plain enum; " + en.name +
                                                      "'s cases carry values (use meta.Cases<" + en.name + "> to walk them)");
        const Expr& base = *field.kids[0];
        auto caseOf = [&](const VariantInfo& vi) {
            auto f = MetaLiteral(ExprKind::Field, e, vi.name);
            f->kids.push_back(CloneExpr(&base));
            return f;
        };
        if (member == "Cases") {
            if (e.kids.size() != 1) Fail("OS2005", field.line, field.col, "`" + en.name + ".Cases()` takes no arguments");
            Expr arr;
            arr.kind = ExprKind::ArrayLit;
            arr.line = e.line;
            arr.col = e.col;
            for (const VariantInfo& vi : en.variants) arr.kids.push_back(caseOf(vi));
            e = std::move(arr);
            return CheckInner(e, nullptr);
        }
        // FromValue(n): `match (n) { 0 => E.A ... _ => None }`, an E? (None when n is not a case's number)
        if (e.kids.size() != 2) Fail("OS2005", field.line, field.col, "`" + en.name + ".FromValue(n)` takes one whole number");
        const Type* opt = OptionalOf(en.type, e.line, e.col);
        Expr m;
        m.kind = ExprKind::MatchExpr;
        m.line = e.line;
        m.col = e.col;
        auto st = std::make_shared<Stmt>();
        st->kind = StmtKind::Match;
        st->line = e.line;
        st->col = e.col;
        Expr& n = *e.kids[1];
        const Type* nt = Check(n, IsLiteralConst(n) ? en.tagType : nullptr);
        if (!nt->IsInt()) FailAt("OS2002", n, "`" + en.name + ".FromValue` takes a whole number, found " + nt->name);
        n.prechecked = true;
        m.kids.push_back(std::move(e.kids[1]));
        std::set<i128> seen;
        for (const VariantInfo& vi : en.variants) {
            if (!seen.insert(vi.value).second) continue;  // two names for one number: the first
            MatchArm arm;
            arm.line = e.line;
            arm.col = e.col;
            arm.pattern.kind = Pattern::Kind::Literal;
            arm.pattern.literal = MetaNumber(e, vi.value);
            arm.pattern.line = e.line;
            arm.pattern.col = e.col;
            st->arms.push_back(std::move(arm));
            m.kids.push_back(caseOf(vi));
        }
        MatchArm rest;
        rest.line = e.line;
        rest.col = e.col;
        rest.pattern.line = e.line;
        rest.pattern.col = e.col;
        st->arms.push_back(std::move(rest));
        m.kids.push_back(MetaLiteral(ExprKind::Name, e, "None"));
        m.stmt = std::move(st);
        e = std::move(m);
        return CheckInner(e, opt);
    }
    // The enum an array's size names (`float[Color]`), or null when the size is a number.
    const Type* SizeEnum(const Expr& size, const ModScope& ms) {
        std::string name;
        if (size.kind == ExprKind::Name && size.qual.empty() && !ms.consts.count(size.text)) name = size.text;
        else if (size.kind == ExprKind::Field && size.kids[0]->kind == ExprKind::Name) name = size.kids[0]->text + "." + size.text;
        else return nullptr;
        EnumInfo* en = FindEnum(name, ms, size.line, size.col);
        if (!en) return nullptr;
        if (en->isGeneric) FailAt("OS2134", size, "an array indexed by an enum needs a plain enum, not the generic " + en->name);
        LayoutEnum(en->type->enumId);
        if (!CountsFromZero(*en))
            FailAt("OS2134", size, "an array indexed by " + en->name + " needs a plain enum whose cases are numbered 0, 1, 2 ... in "
                                   "order (" + en->name + (en->type->payload ? "'s cases carry values" : " sets other numbers") + ")");
        return en->type;
    }
    // `T[E]`: an array with one element per case of E, indexed by E's values (not by numbers).
    const Type* EnumArrayOf(const Type* elem, const Type* en) {
        auto key = std::make_pair(elem, en);
        auto it = enumArrays_.find(key);
        if (it != enumArrays_.end()) return it->second;
        const long long n = static_cast<long long>(P.enums[static_cast<std::size_t>(en->enumId)].variants.size());
        const Type* t = Make(Type::Kind::Array, WithDim(elem->name, "[" + en->name + "]"), static_cast<int>(n * elem->size), elem->align);
        const_cast<Type*>(t)->elem = elem;
        const_cast<Type*>(t)->count = n;
        const_cast<Type*>(t)->indexEnum = en;
        enumArrays_[key] = t;
        return t;
    }
    std::map<std::pair<const Type*, const Type*>, const Type*> enumArrays_;

    // ---- expressiveness round E1 (2026-12-05; design note "Expressiveness rounds"). Our own design, from the
    // language's own rules (statements, `match`, Optional, typed errors) and general compiler ideas.

    // `+%`, `-%`, `*%`: the wrapping operators (X23).
    static bool WrapOpName(const std::string& op) { return op == "+%" || op == "-%" || op == "*%"; }
    // An ASCII character literal, which is a byte where an unsigned char is wanted (X24).
    static bool ByteLit(const Expr& e) { return e.kind == ExprKind::Char && e.value >= 0 && e.value < 128; }

    // okay.core's Optional template (its index in Program::enums), or -1.
    int OptionalTemplate() {
        if (optTempl_ == -2) {
            optTempl_ = -1;
            if (ModScope* core = FindScope("okay.core")) {
                auto it = core->enums.find("Optional");
                if (it != core->enums.end()) optTempl_ = it->second;
            }
        }
        return optTempl_;
    }
    // T when t is `T?` (okay.core's Optional<T>), else null.
    const Type* OptElem(const Type* t) {
        if (!t || t->kind != Type::Kind::Enum) return nullptr;
        const EnumInfo& en = P.enums[static_cast<std::size_t>(t->enumId)];
        const int templ = OptionalTemplate();
        if (templ < 0 || en.templ != templ || en.targs.size() != 1) return nullptr;
        return en.targs[0];
    }
    // A node that stands for the name of okay.core's Optional (the callee of a case it makes; never checked again).
    static std::unique_ptr<Expr> OptionalNode(int line, int col, const char* member) {
        auto base = std::make_unique<Expr>();
        base->kind = ExprKind::Name;
        base->text = "Optional";
        base->line = line;
        base->col = col;
        auto f = std::make_unique<Expr>();
        f->kind = ExprKind::Field;
        f->text = member;
        f->line = line;
        f->col = col;
        f->kids.push_back(std::move(base));
        return f;
    }
    // The checked value `e` (a T) becomes Has(e), a value of `opt` (T?): X13. What e is moves in, as with
    // Optional<T>.Has(e) written out.
    void WrapHas(Expr& e, const Type* opt) {
        auto inner = std::make_unique<Expr>(std::move(e));
        Consume(*inner, true);
        const int line = inner->line, col = inner->col;
        e = Expr();
        e.kind = ExprKind::Call;
        e.line = line;
        e.col = col;
        e.kids.push_back(OptionalNode(line, col, "Has"));
        e.kids.push_back(std::move(inner));
        e.builtin = kEnumMake;
        e.variant = VariantIndex(P.enums[static_cast<std::size_t>(opt->enumId)], "Has");
        e.kids[0]->variant = e.variant;
        e.ty = opt;
    }
    // `None` alone where a `T?` is wanted (X13).
    const Type* NoneValue(Expr& e, const Type* want) {
        if (!OptElem(want))
            Fail("OS2053", e.line, e.col, "`None` alone needs a `T?` where it goes, to say which one: write `T? x = None`, "
                                          "or Optional<T>.None");
        e.kind = ExprKind::Field;
        e.kids.clear();
        e.kids.push_back(std::make_unique<Expr>());
        e.kids[0]->kind = ExprKind::Name;
        e.kids[0]->text = "Optional";
        e.kids[0]->line = e.line;
        e.kids[0]->col = e.col;
        e.variant = VariantIndex(P.enums[static_cast<std::size_t>(want->enumId)], "None");
        e.builtin = kEnumMake;
        return want;
    }

    // The word a Leave node is written with.
    static std::string LeaveWord(const Expr& e) {
        switch (e.stmt->kind) {
        case StmtKind::Throw: return "throw";
        case StmtKind::Return: return "return";
        case StmtKind::Break: return "break";
        default: return "continue";
        }
    }
    // `throw E.Case` as a value, or `return v` / `break` / `continue` after `catch` (X6, X14): checked as the
    // statement it is; no path goes on from it.
    void LeaveCheck(Expr& e) {
        Statement(*e.stmt);
        flow.dead = true;
    }

    // The local variable v is changed, moved out of or lent with `ref` here: the names of patterns that point into it
    // cannot be used after this (round E1; the same for `match` names).
    // The same for a change of the place `place` inside v: when that part holds no text (a number field), the views of
    // v's text stay good (round E5: `t.suffix = true` does not move the bytes of `t.text`).
    void ChangedPlace(const Expr& place, int v, int line, int col) {
        GuardPlaceChanged(&place, v, line, col);  // UH-3: not while a Guard of a Mutex inside it lives
        if (v < 0) return;
        if (fn->vars[static_cast<std::size_t>(v)].refLocal && fn->vars[static_cast<std::size_t>(v)].lentFrom >= 0)
            StaleViews(fn->vars[static_cast<std::size_t>(v)].lentFrom, line, col);  // round E6: changed through a `ref` local
        // design note 98: a `ref` local into another part of v (another field, another List) still names its place
        const Loc changed = place.kind != ExprKind::Name ? LocOf(&place, false) : Loc{};
        for (std::size_t i = 0; i < fn->vars.size(); ++i) {
            const VarInfo& r = fn->vars[i];
            if (r.lentFrom != v) continue;
            if (changed.root == v && r.refLocal && r.lentPathKnown) {
                Loc at;
                at.root = v;
                for (const std::string& st : r.lentPath) at.steps.push_back({st, nullptr});
                if (Compare(at, changed) == Rel::Apart) continue;
            }
            MarkMoved(static_cast<int>(i), line, col);
        }
        if (place.kind != ExprKind::Name && place.ty && !OwnsText(place.ty) && !SeesText(place.ty)) return;
        StaleViews(v, line, col);
    }
    void ChangedRoot(int v, int line, int col) {
        if (v < 0) return;
        GuardPlaceChanged(nullptr, v, line, col);  // UH-3
        for (std::size_t i = 0; i < fn->vars.size(); ++i)
            if (fn->vars[i].lentFrom == v) MarkMoved(static_cast<int>(i), line, col);
        StaleViews(v, line, col);
    }

    // Whether the pattern names a value.
    static bool PatternBinds(const Pattern& p) {
        if (p.kind == Pattern::Kind::Bind) return true;
        for (const Pattern& s : p.subs)
            if (PatternBinds(s)) return true;
        return false;
    }
    // Whether a condition is a chain of tests joined by `&&` in which some test is `x is ..` (then its tests are
    // checked one by one, and what they name lives in the part the condition guards).
    static bool TestsWithIs(const Expr& e) {
        if (e.kind == ExprKind::Binary && e.op == "&&") return TestsWithIs(*e.kids[0]) || TestsWithIs(*e.kids[1]);
        return e.kind == ExprKind::IsType;
    }
    // The tests of a condition joined by `&&`, left to right: a test `x is ..` may name what it finds there (the names
    // are seen by the tests after it and by the part the condition guards).
    void CondChain(Expr& e) {
        bool first = true;
        CondTests(e, first);
    }
    void CondTests(Expr& e, bool& first) {
        if (e.kind == ExprKind::Binary && e.op == "&&") {
            CondTests(*e.kids[0], first);
            CondTests(*e.kids[1], first);
            e.ty = boolT;
            return;
        }
        if (e.kind == ExprKind::IsType) {
            bindAt_ = &e;
            bindFirst_ = first;
        }
        Condition(e);
        bindAt_ = nullptr;
        first = false;
    }
    // Whether the checked place `e` is reached through a class object (a field of one).
    static bool ThroughObject(const Expr& e) {
        const Expr* x = &e;
        for (;;) {
            if (x->kind == ExprKind::Field && !x->kids.empty() && x->variant < 0) {
                if (x->kids[0]->ty && x->kids[0]->ty->isClass) return true;
                x = x->kids[0].get();
            } else if (x->kind == ExprKind::Index && !x->kids.empty()) {
                x = x->kids[0].get();
            } else {
                return false;
            }
        }
    }
    // `x is Has(v)`, `t is Token.Number(n)`, `x is None` (X13): a test of the enum value x against a pattern. Names in
    // the pattern borrow from x, and only a test of a condition may have them (CondTests).
    const Type* IsPattern(Expr& e) {
        Expr& subj = *e.kids[0];
        const Type* st = Check(subj, nullptr);
        if (st->kind != Type::Kind::Enum)
            FailAt("OS2002", subj, "`is " + e.pattern->name + "(..)` tests an enum value (such as a `T?`), not " + A(st->name));
        Consume(subj, false);
        const bool binds = PatternBinds(*e.pattern);
        if (binds && bindAt_ != &e)
            FailAt("OS2104", e, "a pattern after `is` names a value only in the condition of `if` or `while` (alone or joined "
                                "with `&&`): write the test there, or use `_` instead of the name");
        if (binds && !bindFirst_ && ((IsTemporary(subj) && NeedsCleanup(st)) || ThroughObject(subj)))
            FailAt("OS2104", subj, "this `is` test names a value inside " +
                                       std::string(ThroughObject(subj) ? "a field of a class object" : "a new value that needs cleanup") +
                                       ", and it is not the first test of the condition: put the value in a variable first");
        if (binds) bindAt_ = nullptr;
        Pattern& p = *e.pattern;
        if (p.kind == Pattern::Kind::Bind) p.kind = Pattern::Kind::Variant;  // `x is Name` where Name is a case
        bindRoot_ = RootVar(&subj);
        if (SeesText(st)) {  // round E5, the view rule: the names the pattern gives look into what subj looks into
            ViewRoots(subj, bindViews_);
            if (bindRoot_ >= 0) AddRoot(bindViews_, bindRoot_);
        }
        BindPattern(p, st, true);
        bindRoot_ = -1;
        bindViews_.clear();
        return boolT;
    }

    // Whether a value of type t can look into memory it does not own (a string_view, a slice, a pointer, or a
    // struct or enum holding one).
    bool HoldsView(const Type* t, int depth = 0) {
        if (depth > 16) return false;
        switch (t->kind) {
        case Type::Kind::Str:
        case Type::Kind::Slice:
        case Type::Kind::Ptr: return true;
        case Type::Kind::Struct:
            if (t->isClass) return false;
            for (const FieldInfo& f : P.structs[static_cast<std::size_t>(t->structId)].fields)
                if (HoldsView(f.type, depth + 1)) return true;
            return false;
        case Type::Kind::Enum:
            for (const VariantInfo& v : P.enums[static_cast<std::size_t>(t->enumId)].variants)
                for (const FieldInfo& f : v.fields)
                    if (HoldsView(f.type, depth + 1)) return true;
            return false;
        case Type::Kind::Array: return HoldsView(t->elem, depth + 1);
        default: return false;
        }
    }
    // A new value only lent inside `e` (it ends when the branch ends).
    static const Expr* LentTemporary(const Expr& e) {
        if (e.dropAfter) return &e;
        for (const auto& k : e.kids)
            if (k)
                if (const Expr* f = LentTemporary(*k)) return f;
        if (e.orElse && e.orElse->kind != ExprKind::Leave)
            if (const Expr* f = LentTemporary(*e.orElse)) return f;
        return nullptr;
    }
    // A branch's value of type t must not look into a new value that ends with the branch (it would be gone).
    void BranchKeeps(const Expr& v, const Type* t) {
        if (!HoldsView(t)) return;
        if (const Expr* tmp = LentTemporary(v))
            FailAt("OS2108", *tmp, "this branch gives " + A(t->name) + " that looks into a new value made here, which ends "
                                   "with the branch: keep that value in a variable before the `if`, `match` or `??`");
    }

    // One branch of an `if`, an arm of a `match` (used as a value) or the right side of `??`: its value, checked
    // where `want` is wanted (if known), or a Leave (`throw ..`): then null.
    const Type* BranchValue(Expr& v, const Type* want) {
        if (v.kind == ExprKind::Leave) {
            LeaveCheck(v);
            return nullptr;
        }
        const Type* t = Check(v, want);
        if (t == voidT) FailAt("OS2002", v, "expected a value, found void (a branch of an `if` or `match` used as a value gives one)");
        if (want) {
            Require(v, t, want);
            t = want;
        }
        Consume(v, true);
        return t;
    }
    // The one type of the branches `vals` (with the types BranchValue gave): `want` if known; else the type of the
    // first branch that is not a bare literal (literals then take it), else the first one's.
    const Type* BranchType(std::vector<std::pair<Expr*, const Type*>>& vals, const Type* want, const Expr& at) {
        const Type* t = want;
        if (!t)
            for (auto& v : vals)
                if (v.second && !IsAnyLiteral(*v.first)) {
                    t = v.second;
                    break;
                }
        if (!t)
            for (auto& v : vals)
                if (v.second) {
                    t = v.second;
                    break;
                }
        if (!t) FailAt("OS2002", at, "every branch leaves (`throw`, `return`, ...): there is no value to give");
        for (auto& v : vals) {
            if (!v.second) {
                v.first->ty = t;
                continue;
            }
            if (!want && IsAnyLiteral(*v.first) && v.second != t) v.second = Check(*v.first, t);
            if (!want) {
                if (v.second != t && !(v.second->IsInt() && t->IsInt()) && !(v.second->IsFloat() && t->IsFloat()) &&
                    !OptElem(t) && t->kind != Type::Kind::Iface && t->kind != Type::Kind::Slice)
                    FailAt("OS2002", *v.first, "this branch gives " + A(v.second->name) + ", the first one " + A(t->name) +
                                                   ": the branches of an `if` or `match` used as a value give one type");
                Require(*v.first, v.second, t);
            }
            BranchKeeps(*v.first, t);
        }
        return t;
    }

    // if (c) a else b as a value (X6); `a?.b` read as `if (a is Has($o)) $o.b else None` (X13, op "?.").
    const Type* IfValue(Expr& e, const Type* want) {
        Expr& cond = *e.kids[0];
        Expr& a = *e.kids[1];
        Expr& b = *e.kids[2];
        const bool chain = e.op == "?.";
        if (chain) {
            Expr& subj = *cond.kids[0];
            const Type* st = Check(subj, nullptr);
            if (!OptElem(st)) FailAt("OS2002", subj, "`?.` needs a `T?` on its left (an Optional), found " + st->name);
            subj.prechecked = true;
        }
        scopes.emplace_back();  // what an `is` test of the condition names is seen in the first branch only
        CondChain(cond);
        std::map<std::string, int> named = std::move(scopes.back());
        scopes.pop_back();
        const Flow start = flow;
        if (chain) {
            scopes.push_back(std::move(named));
            const Type* u = Check(a, nullptr);
            scopes.pop_back();
            if (u == voidT) {  // `a?.Grow()`: runs only when a holds a value; gives nothing
                Consume(a, false);
                flow = Merge(flow, start);
                return voidT;
            }
            const Type* rt = OptElem(u) ? u : OptionalOf(u, e.line, e.col);  // `a?.b?.c`: one `?`, not two
            Require(a, u, rt);
            Consume(a, true);
            BranchKeeps(a, rt);
            const Flow afterA = flow;
            flow = start;
            Check(b, rt);
            flow = Merge(afterA, flow);
            return rt;
        }
        std::vector<std::pair<Expr*, const Type*>> vals;
        scopes.push_back(std::move(named));
        vals.emplace_back(&a, BranchValue(a, want));
        scopes.pop_back();
        const Flow afterA = flow;
        flow = start;
        vals.emplace_back(&b, BranchValue(b, want));
        flow = Merge(afterA, flow);
        return BranchType(vals, want, e);
    }

    // match (v) { pattern => value ... } as a value (X6): the arms' values have one type; coverage as for the statement.
    const Type* MatchValue(Expr& e, const Type* want) {
        std::vector<std::pair<Expr*, const Type*>> vals;
        MatchCore(*e.stmt, *e.kids[0], [&](std::size_t i, MatchArm&) {
            Expr& v = *e.kids[i + 1];
            vals.emplace_back(&v, BranchValue(v, want));
        });
        return BranchType(vals, want, e);
    }

    // a ?? b (X13): the value inside the `T?` a (it moves out), or b, worked out only when a is None. b may be a T, a
    // T? (then the result is a T?) or `throw ..`.
    const Type* CoalesceValue(Expr& e, const Type* want) {
        Expr& a = *e.kids[0];
        Expr& b = *e.kids[1];
        const Type* at = Check(a, nullptr);
        const Type* inner = OptElem(at);
        if (!inner) FailAt("OS2002", a, "`??` needs a `T?` on its left (an Optional), found " + at->name);
        Consume(a, true);
        const Flow start = flow;
        const Type* rt = inner;
        if (b.kind == ExprKind::Leave) {
            b.ty = inner;
            LeaveCheck(b);
        } else {
            const Type* bt = Check(b, OptElem(want) && want == at ? at : inner);
            if (bt == at) rt = at;
            else Require(b, bt, inner);
            Consume(b, true);
            BranchKeeps(b, rt);
        }
        flow = Merge(start, flow);
        (void)want;
        return rt;
    }

    // v with { f = x, .. } (X3): a copy of the struct v (moved when it needs cleanup) with those fields changed.
    const Type* WithValue(Expr& e) {
        Expr& base = *e.kids[0];
        const Type* bt = Check(base, nullptr);
        if (bt->kind != Type::Kind::Struct)
            FailAt("OS2107", base, "`with` makes a changed copy of a struct value, found " + bt->name);
        if (bt->isClass)
            FailAt("OS2107", base, bt->name + " is a class (its values refer to one shared object): `with` copies only struct "
                                   "values (make a new object with " + bt->name + "(..))");
        Consume(base, true);
        const StructInfo& si = P.structs[static_cast<std::size_t>(bt->structId)];
        std::set<std::string> seen;
        for (std::size_t i = 0; i < e.fieldNames.size(); ++i) {
            const FieldInfo* f = NamedField(e, i, si, seen);
            if (f->type->kind == Type::Kind::Weak)
                Fail("OS2107", e.fieldLines[i], e.fieldCols[i], "`" + f->name + "` is a `weak` field: set it with `=` after the copy");
            Expr& v = *e.kids[i + 1];
            Require(v, Check(v, f->type), f->type);
            Consume(v, true);
        }
        return bt;
    }

    // `P(a, b)` for a struct or class with no constructor (X3): made from its fields in the order they are written;
    // fields with a starting value may be left off the end. Becomes the struct literal `P { x = a, y = b }`.
    // The checks of `P(x: 1, y: 2)` made from the fields with names (design note 75) that come before the field
    // values are looked at: each name a field's, none twice, none unnamed after a named one.
    template <class Decl>
    void NamedFieldArgs(const Expr& e, const Decl& sd, const Expr& callee) {
        std::set<std::string> given;
        bool named = false;
        for (std::size_t i = 0; i + 1 < e.kids.size(); ++i) {
            const std::string n = i < e.argNames.size() ? e.argNames[i] : std::string();
            const int nl = i < e.argNameLines.size() ? e.argNameLines[i] : e.kids[i + 1]->line;
            const int nc = i < e.argNameCols.size() ? e.argNameCols[i] : e.kids[i + 1]->col;
            std::string field = n;
            if (n.empty()) {
                if (named)
                    Fail("OS2195", nl, nc, "a value without a name cannot follow a named one (in `" + sd.decl->name +
                                               "(..)`): name it too, or put it before the named ones");
                if (i >= sd.decl->fields.size())
                    Fail("OS2005", callee.line, callee.col, "`" + sd.decl->name + "(..)` is made from its fields and takes at most " +
                                                                Plural(sd.decl->fields.size(), "argument"));
                field = sd.decl->fields[i].name;
            } else {
                named = true;
                bool found = false;
                std::string all;
                for (const FieldDecl& fd : sd.decl->fields) {
                    found = found || fd.name == n;
                    all += (all.empty() ? "" : ", ") + fd.name;
                }
                if (!found)
                    Fail("OS2193", nl, nc, "`" + sd.decl->name + "(..)` is made from its fields, and it has no field `" + n +
                                               "` (its fields: " + (all.empty() ? std::string("none") : all) + ")");
            }
            if (!given.insert(field).second)
                Fail("OS2194", nl, nc, "`" + field + "` is given twice in `" + sd.decl->name + "(..)`");
        }
    }
    const Type* MadeFromFields(Expr& e, Expr& callee, const Type* t, const std::vector<const Type*>& pre) {
        const StructInfo& si = P.structs[static_cast<std::size_t>(t->structId)];
        const std::size_t nargs = e.kids.size() - 1;
        const bool named = !e.argNames.empty();  // `P(x: 1, y: 2)` (design note 75): the values go to those fields
        if (named) {
            NamedFieldArgs(e, si, callee);
        } else {
            std::string names;
            for (std::size_t k = 0; k < si.fields.size(); ++k) names += (k ? ", " : "") + si.fields[k].name;
            if (nargs > si.fields.size())
                Fail("OS2005", callee.line, callee.col,
                     "`" + si.name + "(..)` is made from its fields in order (" + names + "): it takes at most " +
                         Plural(si.fields.size(), "argument") + ", got " + std::to_string(nargs));
            for (std::size_t k = nargs; k < si.fields.size(); ++k)
                if (!si.decl->fields[k].init && si.fields[k].type->kind != Type::Kind::Weak)
                    Fail("OS2005", callee.line, callee.col,
                         "`" + si.name + "(..)` is made from its fields in order (" + names + "), and `" + si.fields[k].name +
                             "` has no starting value: it takes at least " + Plural(k + 1, "argument") + ", got " + std::to_string(nargs));
        }
        if (e.tryKind)
            Fail("OS2094", callee.line, callee.col, "making " + si.name + " from its fields cannot fail: remove `" +
                                                        std::string(e.tryKind == 1 ? "try" : "catch") + "`");
        std::vector<std::unique_ptr<Expr>> args;
        std::vector<std::string> fieldNames;
        std::vector<int> lines, cols;
        for (std::size_t i = 1; i < e.kids.size(); ++i) {
            if (e.kids[i]->refArg || e.kids[i]->ownArg)
                FailAt("OS2048", *e.kids[i], "a value made from its fields takes its values as they are: leave `ref`/`own` out");
            if (i - 1 < pre.size() && pre[i - 1]) e.kids[i]->prechecked = true;  // checked while working out `<T>`
            // the field a value sets: its name, or (positional) the field in that place; its values run as written
            const std::string n = named && i - 1 < e.argNames.size() ? e.argNames[i - 1] : std::string();
            fieldNames.push_back(n.empty() ? si.fields[i - 1].name : n);
            lines.push_back(n.empty() ? e.kids[i]->line : e.argNameLines[i - 1]);
            cols.push_back(n.empty() ? e.kids[i]->col : e.argNameCols[i - 1]);
            args.push_back(std::move(e.kids[i]));
        }
        e.kind = ExprKind::StructLit;
        e.text = si.name;
        e.builtin = kNoBuiltin;
        e.made = nullptr;
        e.callee = -1;
        e.kids = std::move(args);
        e.fieldNames = std::move(fieldNames);
        e.fieldLines = std::move(lines);
        e.fieldCols = std::move(cols);
        e.argNames.clear();
        e.argNameLines.clear();
        e.argNameCols.clear();
        return StructFields(e, si);
    }

    // The case of the error enum `want` written `Case(from err e)`, or -1 (X14).
    int FromCase(const Type* want, const Type* err) {
        if (!want || want->kind != Type::Kind::Enum) return -1;
        const EnumInfo& en = P.enums[static_cast<std::size_t>(want->enumId)];
        for (std::size_t i = 0; i < en.variants.size(); ++i) {
            const VariantInfo& v = en.variants[i];
            if (v.decl && v.decl->fields.size() == 1 && v.decl->fields[0].isFrom && v.fields.size() == 1 &&
                v.fields[0].type == err)
                return static_cast<int>(i);
        }
        return -1;
    }

    const Type* StructLit(Expr& e) {
        const StructInfo* found = e.text.compare(0, 5, "$type") == 0 && typeRefs_.count(e.text)  // made by the checker
                                      ? &P.structs[static_cast<std::size_t>(typeRefs_.at(e.text)->structId)]
                                      : FindStruct(e.text, *mod, e.line, e.col);
        if (!found) FailMeant("OS2001", e.line, e.col, "unknown type `" + e.text + "`", e.text, TypeNamesIn(*mod));
        if (found->isGeneric || !e.typeArgs.empty()) {
            if (found->isGeneric && e.typeArgs.empty())
                Fail("OS2053", e.line, e.col, "write the type arguments: " + found->name + "<" + ParamList(found->decl->typeParams) + "> { .. }");
            TypeRef r;
            r.kind = TypeRef::Kind::Named;
            r.name = e.text;
            r.line = e.line;
            r.col = e.col;
            r.args = CloneTypes(e.typeArgs);
            found = &P.structs[static_cast<std::size_t>(Resolve(r, *mod)->structId)];
        }
        return StructFields(e, *found);
    }
    // The field named by e.fieldNames[i] of a struct literal or a `with` (OS2010 when si has none, OS2004 when it is
    // named twice; `seen` keeps the names so far).
    const FieldInfo* NamedField(const Expr& e, std::size_t i, const StructInfo& si, std::set<std::string>& seen) {
        const std::string& n = e.fieldNames[i];
        const FieldInfo* f = nullptr;
        std::size_t at = 0;
        for (std::size_t k = 0; k < si.fields.size(); ++k)
            if (si.fields[k].name == n) {
                f = &si.fields[k];
                at = k;
            }
        if (!f) FailMeant("OS2010", e.fieldLines[i], e.fieldCols[i], si.name + " has no field `" + n + "`", n, MemberNames(si, true, false));
        // design note 75: a value made or copied here sets only the fields this code may use (a tuple's items have no
        // names to use: OS2162)
        if (si.name.compare(0, 1, "(") != 0)
            NeedField(si.type->structId, at, e.fieldLines[i], e.fieldCols[i],
                  e.kind == ExprKind::With ? "" : "; a value with fields others cannot set is made by its constructor");
        if (!seen.insert(n).second) Fail("OS2004", e.fieldLines[i], e.fieldCols[i], "field `" + n + "` is set twice");
        return f;
    }
    // The fields of a struct literal (or of `P(a, b)` made from the fields, round E1): each given value moves in; a
    // field left out takes its starting value.
    const Type* StructFields(Expr& e, const StructInfo& si) {
        if (si.isClass) MakesObject(si.type);  // `C { a = .. }`: a new object with these fields, Init not run (38.7)
        std::set<std::string> seen;
        for (std::size_t i = 0; i < e.fieldNames.size(); ++i) {
            const FieldInfo* f = NamedField(e, i, si, seen);
            if (f->type->kind == Type::Kind::Weak) {  // a weak field: given the object (or a `T?`) it refers to
                const Type* opt = OptionalOf(f->type->elem, e.line, e.col);
                const Type* rt = Check(*e.kids[i], opt);
                if (rt != opt) Require(*e.kids[i], rt, f->type->elem);
                Consume(*e.kids[i], false);
                continue;
            }
            Require(*e.kids[i], Check(*e.kids[i], f->type), f->type);
            Consume(*e.kids[i], true);
        }
        for (std::size_t k = 0; k < si.fields.size(); ++k) {
            const FieldInfo& fi = si.fields[k];
            if (seen.count(fi.name) || fi.type->kind == Type::Kind::Weak) continue;  // a weak field left out starts empty
            const FieldDecl& fd = si.decl->fields[k];
            if (!fd.init)
                Fail("OS2010", e.line, e.col, "field `" + fi.name + "` of " + si.name + " is not set (and has no starting value)");
            // a field left out takes its starting value, worked out here
            std::unique_ptr<Expr> v = CloneExpr(fd.init.get());
            v->line = e.line;
            v->col = e.col;
            CheckOutside(*v, fi.type, si.module, &si.tbind);
            Consume(*v, true);
            e.kids.push_back(std::move(v));
            e.fieldNames.push_back(fi.name);
            e.fieldLines.push_back(e.line);
            e.fieldCols.push_back(e.col);
        }
        return si.type;
    }
};

}  // namespace

std::unique_ptr<Program> CheckProgram(std::vector<std::unique_ptr<ModuleFile>> files, Target target, bool objectMode,
                                      CheckReport* report, const FreestandingBuild& free, bool hosted) {
    auto p = std::make_unique<Program>();
    p->hosted = hosted;
    p->files = std::move(files);
    p->objectMode = objectMode || free.on;  // design note 123: no main of ours
    p->freestanding = free.on;
    p->freestandingExe = free.on && free.executable;
    p->entry = free.entry;
    Checker c(*p, target, report);
    if (!report) {
        c.Run();
        return p;
    }
    c.RunKeeping();
    return p;
}

}  // namespace native
}  // namespace okayscript
