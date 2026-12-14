// The compiler's warnings that need no types (Warn.hpp, design note 117): a walk of one file's syntax tree as the
// parser made it. Our own code.
#include "Warn.hpp"

#include <cstring>
#include <map>
#include <set>

namespace okayscript {
namespace native {

namespace {

bool WordChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

class Walker {
public:
    Walker(int file, WarnList& out) : file_(file), out_(out) {}

    // What a local name would hide (OS3007): the module's functions and types, the prelude's functions, `print` and
    // `panic`; each with the words that say what it is. (Hiding a local, a parameter, a field or a module variable is
    // already a mistake, OS2004; an import's name is not listed: `text` beside `import okay.text` is too common, and a
    // use of `text.Name` under the local is refused anyway.)
    std::map<std::string, std::string> hidden;

    // One function (or method). `params`: whether an unused parameter is reported (not for a method of a type that
    // lists interfaces, a C function, an accessor: their shape is fixed by something else).
    void Func(const FuncDecl& f, bool params) {
        if (!f.body) return;
        topLevel_ = f.generated;
        scopes_.emplace_back();
        const std::size_t first = decls_.size();
        if (params && !f.cExport && !f.cExtern && !f.generated && f.propertyOf.empty())
            for (const Param& p : f.params) {
                // a parameter of a generic's own type parameter may be there only to say the type (`Kind<T>(T x)`)
                bool carriesType = false;
                for (const TypeParam& tp : f.typeParams)
                    if (p.type && p.type->kind == TypeRef::Kind::Named && p.type->name == tp.name) carriesType = true;
                if (!carriesType) Declare(p.name, p.line, p.col, true);
            }
        for (const Param& p : f.params)
            if (p.def) E(*p.def);
        S(*f.body);
        Leave(first);
    }

private:
    struct Decl {
        std::string name;
        int line = 0, col = 0;
        bool param = false;
        int reads = 0, writes = 0;
    };
    int file_;
    WarnList& out_;
    bool topLevel_ = false;  // the function is a program file's top-level code
    bool collect_ = false;   // only note every name that is written (Names)
    std::set<std::string> written_;
public:
    // Every name the functions of a program file write: a top-level variable one of them names is not "unused" (the
    // checker refuses that use with OS2112, which says what to do).
    void Names(const FuncDecl& f) {
        if (!f.body || f.generated) return;
        collect_ = true;
        scopes_.emplace_back();
        S(*f.body);
        scopes_.pop_back();
        decls_.clear();
        collect_ = false;
    }
private:
    std::vector<Decl> decls_;
    std::vector<std::vector<int>> scopes_;  // per open scope: indices into decls_

    void Declare(const std::string& name, int line, int col, bool param) {
        if (name.empty() || name[0] == '_' || name.find('$') != std::string::npos) return;
        auto h = hidden.find(name);
        if (h != hidden.end() && !collect_ && line > 0)
            out_.ready.push_back(Make("OS3007", line, col,
                                      std::string(param ? "the parameter `" : "the variable `") + name + "` hides " +
                                          h->second + " here (rename it, or name it `_" + name + "`)"));
        Decl d;
        d.name = name;
        d.line = line;
        d.col = col;
        d.param = param;
        scopes_.back().push_back(static_cast<int>(decls_.size()));
        decls_.push_back(std::move(d));
    }
    Decl* Find(const std::string& name) {
        for (auto sc = scopes_.rbegin(); sc != scopes_.rend(); ++sc)
            for (auto it = sc->rbegin(); it != sc->rend(); ++it)
                if (decls_[static_cast<std::size_t>(*it)].name == name) return &decls_[static_cast<std::size_t>(*it)];
        return nullptr;
    }
    Diagnostic Make(const char* code, int line, int col, const std::string& message) {
        Diagnostic d;
        d.code = code;
        d.file = file_;
        d.line = line;
        d.col = col;
        d.message = message;
        d.warning = true;
        return d;
    }
    // The scope ends: what it declared and never used.
    void Leave(std::size_t first) {
        for (int idx : scopes_.back()) {
            const Decl& d = decls_[static_cast<std::size_t>(idx)];
            if (d.reads > 0 || collect_) continue;
            if (topLevel_ && written_.count(d.name)) continue;
            if (d.param && d.writes > 0) continue;  // a `ref` parameter that is only set: setting it is its use
            if (d.param) {
                out_.ready.push_back(Make("OS3002", d.line, d.col,
                                          "the parameter `" + d.name + "` is never used (name it `_" + d.name +
                                              "` if that is meant)"));
                continue;
            }
            WarnVar v;
            v.name = d.name;
            if (d.writes > 0)
                v.d = Make("OS3005", d.line, d.col, "`" + d.name + "` is given a value that is never read");
            else
                v.d = Make("OS3001", d.line, d.col,
                           "the variable `" + d.name + "` is never used (remove it, or name it `_" + d.name + "`)");
            out_.vars.push_back(std::move(v));
        }
        scopes_.pop_back();
        if (scopes_.empty()) decls_.resize(first);
    }
    void Scope(const Stmt* s) {
        if (!s) return;
        scopes_.emplace_back();
        S(*s);
        Leave(0);
    }

    // What always leaves the block it is in: the word for the message, or null.
    static const char* Leaves(const Stmt& s) {
        switch (s.kind) {
        case StmtKind::Return: return "return";
        case StmtKind::Break: return "break";
        case StmtKind::Continue: return "continue";
        case StmtKind::Throw: return "throw";
        case StmtKind::ExprStmt:
            if (s.expr && s.expr->kind == ExprKind::Call && !s.expr->kids.empty() && s.expr->kids[0] &&
                s.expr->kids[0]->kind == ExprKind::Name && s.expr->kids[0]->text == "panic" && s.expr->tryKind == 0)
                return "panic";
            return nullptr;
        default: return nullptr;
        }
    }
    void Stmts(const std::vector<std::unique_ptr<Stmt>>& body) {
        bool told = false;
        for (std::size_t i = 0; i < body.size(); ++i) {
            if (!body[i]) continue;
            if (!told && i > 0 && body[i - 1] && body[i]->line > 0) {
                if (const char* word = Leaves(*body[i - 1])) {
                    told = true;
                    if (!collect_) out_.ready.push_back(Make("OS3004", body[i]->line, body[i]->col,
                                              std::string("this code is never reached: the `") + word +
                                                  "` before it always leaves"));
                }
            }
            S(*body[i]);
        }
    }

    void P(const Pattern& p) {
        if (p.literal) E(*p.literal);
        if (p.high) E(*p.high);
        for (const Pattern& s : p.subs) P(s);
    }
    void S(const Stmt& s) {
        switch (s.kind) {
        case StmtKind::Block:
        case StmtKind::Unsafe:
            scopes_.emplace_back();
            Stmts(s.body);
            Leave(0);
            break;
        case StmtKind::VarDecl:
            if (s.expr) E(*s.expr);
            // `ref var x = place` is another name of the place: setting it is a use of the place
            if (!s.names.empty()) {
                for (const std::string& n : s.names) Declare(n, s.nameLine ? s.nameLine : s.line, s.nameCol ? s.nameCol : s.col, false);
                // several names share one position: only the first unused one would be told apart by the checker
            } else if (!s.byRef) {
                Declare(s.name, s.nameLine ? s.nameLine : s.line, s.nameCol ? s.nameCol : s.col, false);
            }
            break;
        case StmtKind::Assign:
            if (s.expr) E(*s.expr);
            if (s.target) {
                Decl* d = s.op == "=" && s.target->kind == ExprKind::Name ? Find(s.target->text) : nullptr;
                if (d) ++d->writes;
                else E(*s.target);
            }
            break;
        case StmtKind::For:
        case StmtKind::ForEach:
        case StmtKind::While:
        case StmtKind::DoWhile:
        case StmtKind::FieldLoop:
            scopes_.emplace_back();
            if (s.init) S(*s.init);
            if (s.expr) E(*s.expr);
            if (s.step) S(*s.step);
            Scope(s.loop.get());
            Leave(0);
            break;
        default:
            if (s.expr) E(*s.expr);
            if (s.target) E(*s.target);
            if (s.choice) E(*s.choice);
            if (s.init) S(*s.init);
            if (s.step) S(*s.step);
            for (const auto& cv : s.caseValues)
                for (const auto& v : cv)
                    if (v) E(*v);
            if (s.kind == StmtKind::Switch || s.kind == StmtKind::Defer) {
                for (const auto& b : s.body) Scope(b.get());
            } else {
                Stmts(s.body);
            }
            Scope(s.thenS.get());
            Scope(s.elseS.get());
            Scope(s.loop.get());
            for (const MatchArm& a : s.arms) {
                P(a.pattern);
                if (a.guard) E(*a.guard);
                Scope(a.body.get());
            }
            break;
        }
    }
    void E(const Expr& e) {
        if (e.kind == ExprKind::Name) {
            if (collect_) written_.insert(e.text);
            if (Decl* d = Find(e.text)) ++d->reads;
        }
        for (const auto& k : e.kids)
            if (k) E(*k);
        if (e.orElse) E(*e.orElse);
        if (e.lambda && e.lambda->body) {
            for (const Param& p : e.lambda->params)
                if (p.def) E(*p.def);
            Scope(e.lambda->body.get());
        }
        if (e.stmt) Scope(e.stmt.get());
        if (e.pattern) P(*e.pattern);
        if (e.attr)
            for (const auto& a : e.attr->args)
                if (a) E(*a);
    }
};

// A file whose import is in use without its name being written: it adds methods to types, C functions, or attributes.
bool UsedByImporting(const ModuleFile& m) {
    if (!m.extends.empty() || !m.exportLists.empty() || !m.attributes.empty()) return true;
    for (const FuncDecl& f : m.funcs)
        if (f.cExport) return true;
    return false;
}

void Imports(const ModuleFile& m, int file, const std::string& source, const std::vector<const ModuleFile*>& imported,
             WarnList& out) {
    // The standard library's own files import modules the compiler looks into by name (okay.core's okay.hash for a
    // Map's keys): those imports are in use without being written.
    if (m.imports.empty() || IsLibraryModule(m.name)) return;
    // the text after the last import line (the imports themselves do not count as uses)
    std::size_t from = 0;
    int lastLine = 0;
    for (const ImportDecl& im : m.imports) lastLine = im.line > lastLine ? im.line : lastLine;
    for (int l = 0; l < lastLine && from != std::string::npos; ++l) {
        from = source.find('\n', from);
        if (from != std::string::npos) ++from;
    }
    if (from == std::string::npos) from = source.size();
    for (const ImportDecl& im : m.imports) {
        if (im.line <= 0) continue;  // added by the compiler
        const std::size_t dot = im.path.rfind('.');
        const std::string alias = !im.alias.empty() ? im.alias : dot == std::string::npos ? im.path : im.path.substr(dot + 1);
        if (alias.empty() || alias[0] == '_') continue;
        // `spawn` and a call of an `async function` need their module imported and never write its name
        if (im.path == "okay.thread" || im.path == "okay.async") continue;
        bool used = false;
        for (std::size_t at = source.find(alias, from); at != std::string::npos && !used; at = source.find(alias, at + 1)) {
            const std::size_t end = at + alias.size();
            if (at > 0 && (WordChar(source[at - 1]) || source[at - 1] == '.')) continue;
            if (end < source.size() && source[end] == '.') used = true;
        }
        if (used) continue;
        bool known = false;
        for (const ModuleFile* f : imported)
            if (f && f->name == im.path) {
                known = true;
                used = UsedByImporting(*f);
            }
        if (!known || used) continue;
        Diagnostic d;
        d.code = "OS3003";
        d.file = file;
        d.line = im.line;
        d.col = im.col;
        d.message = "`import " + im.path + "` is never used: nothing in this file is written `" + alias + ".name`";
        d.warning = true;
        out.ready.push_back(std::move(d));
    }
}

}  // namespace

void WarnFile(const ModuleFile& m, int file, const std::string& source, const std::vector<const ModuleFile*>& imported,
              WarnList& out) {
    Walker w(file, out);
    auto at = [](int line) { return line > 0 ? " (line " + std::to_string(line) + ")" : std::string(); };
    w.hidden["print"] = "the built-in `print`";
    w.hidden["panic"] = "the built-in `panic`";
    for (const ModuleFile* f : imported)
        if (f && f->name == "okay.core" && &m != f)
            for (const FuncDecl& d : f->funcs)
                if (d.vis == Visibility::Public && !d.generated) w.hidden[d.name] = "the library function `" + d.name + "`";
    for (const StructDecl& d : m.structs) w.hidden[d.name] = "the type `" + d.name + "`" + at(d.line);
    for (const EnumDecl& d : m.enums) w.hidden[d.name] = "the type `" + d.name + "`" + at(d.line);
    for (const InterfaceDecl& d : m.interfaces) w.hidden[d.name] = "the interface `" + d.name + "`" + at(d.line);
    for (const AliasDecl& d : m.aliases) w.hidden[d.name] = "the type `" + d.name + "`" + at(d.line);
    for (const FuncDecl& d : m.funcs)
        if (!d.generated && d.name != "main") w.hidden[d.name] = "the function `" + d.name + "`" + at(d.line);
    if (m.generatedMain) {
        for (const FuncDecl& f : m.funcs) w.Names(f);
        for (const StructDecl& s : m.structs)
            for (const FuncDecl& f : s.methods) w.Names(f);
    }
    for (const FuncDecl& f : m.funcs) w.Func(f, true);
    // a method of a type that lists interfaces has the shape the interface gives it; so does a method `extend` adds
    // with an interface, and a type some `extend` of this file gives an interface
    for (const StructDecl& s : m.structs) {
        bool fixed = !s.implements.empty();
        for (const ExtendDecl& x : m.extends)
            if (x.target && x.target->name == s.name && !x.implements.empty()) fixed = true;
        for (const FuncDecl& f : s.methods) w.Func(f, !fixed);
    }
    for (const ExtendDecl& x : m.extends)
        for (const FuncDecl& f : x.methods) w.Func(f, x.implements.empty());
    for (const InterfaceDecl& i : m.interfaces)
        for (const FuncDecl& f : i.methods) w.Func(f, false);
    Imports(m, file, source, imported, out);
}

bool WarningAllowed(const std::string& source, int line, const std::string& code) {
    std::size_t from = 0;
    for (int l = 1; l < line; ++l) {
        from = source.find('\n', from);
        if (from == std::string::npos) return false;
        ++from;
    }
    std::size_t end = source.find('\n', from);
    if (end == std::string::npos) end = source.size();
    const std::string text = source.substr(from, end - from);
    const std::size_t comment = text.find("//");
    if (comment == std::string::npos) return false;
    const std::size_t allow = text.find("allow(", comment);
    if (allow == std::string::npos) return false;
    const std::size_t close = text.find(')', allow);
    if (close == std::string::npos) return false;
    return text.substr(allow, close - allow).find(code) != std::string::npos;
}

}  // namespace native
}  // namespace okayscript
