// The text of a declaration as OkayScript writes it (DeclText.hpp). Moved out of Lsp.cpp unchanged. Our own code.
#include "DeclText.hpp"

#include <cstdio>

namespace okayscript {
namespace native {

// A number known while compiling as written (`4`, `N * 2`, `-(A + 1)`): literals, names and + - * / %.
static std::string ValueText(const Expr* e) {
    if (!e) return "";
    std::string s;
    if (e->kind == ExprKind::Bool) s = e->boolValue ? "true" : "false";  // design note 123: a `const bool` argument
    else if (e->kind == ExprKind::Char) {  // and a `const char` one, as a literal (a control character or a quote by number)
        char buf[24];
        if (e->value < 0x20 || e->value == 0x7f || e->value == '\'' || e->value == '\\') {
            std::snprintf(buf, sizeof buf, "'\\u{%X}'", static_cast<unsigned>(e->value));
            s = buf;
        } else {
            s = "'" + e->text + "'";
        }
    } else if (e->kind == ExprKind::Unary) s = e->op + ValueText(e->kids[0].get());
    else if (e->kind == ExprKind::Binary) s = ValueText(e->kids[0].get()) + " " + e->op + " " + ValueText(e->kids[1].get());
    else if (e->kind == ExprKind::Field && !e->kids.empty()) s = ValueText(e->kids[0].get()) + "." + e->text;
    else s = e->text;
    return e->parens ? "(" + s + ")" : s;
}

std::string TypeRefText(const TypeRef* t) {
    if (!t) return "void";
    switch (t->kind) {
    case TypeRef::Kind::Ptr: return "ptr<" + TypeRefText(t->elem.get()) + ">";
    case TypeRef::Kind::Slice: return (t->readOnly ? "const " : "") + TypeRefText(t->elem.get()) + "[]";
    case TypeRef::Kind::Func: {  // `(T, U) => R`, or a C function pointer `extern "C" (T) => R` (design note 41)
        std::string s = t->cFunc ? "extern \"C\" (" : "(";
        for (std::size_t i = 0; i < t->args.size(); ++i) s += (i ? ", " : "") + TypeRefText(t->args[i].get());
        return s + ") => " + TypeRefText(t->elem.get());
    }
    case TypeRef::Kind::Value:  // a number for a `const` type parameter (design note 122)
        return ValueText(t->size.get());
    case TypeRef::Kind::Array:
        return TypeRefText(t->elem.get()) + "[" +
               ValueText(t->size.get()) + "]";
    default: {
        std::string s = t->name;
        if (!t->args.empty()) {
            s += "<";
            for (std::size_t i = 0; i < t->args.size(); ++i) s += (i ? ", " : "") + TypeRefText(t->args[i].get());
            s += ">";
        }
        return s;
    }
    }
}

std::string ModeWord(ParamMode m) { return m == ParamMode::Ref ? "ref " : m == ParamMode::Own ? "own " : ""; }

std::string TypeParams(const std::vector<TypeParam>& tps) {
    if (tps.empty()) return "";
    std::string s = "<";
    for (std::size_t i = 0; i < tps.size(); ++i)
        s += (i ? ", " : "") + (tps[i].isConst ? "const " + TypeRefText(tps[i].constType.get()) + " " : std::string()) + tps[i].name +
             (tps[i].constDefault ? " = " + ValueText(tps[i].constDefault.get()) : std::string());  // design note 123
    return s + ">";
}

std::string Signature(const FuncDecl& f, const std::string& owner) {
    std::string s;
    if (f.isMethod ? f.visWritten : f.isPublic) s += std::string(VisibilityWord(f.isMethod ? f.vis : Visibility::Public)) + " ";
    if (f.isUnsafe) s += "unsafe ";
    // `function Name<T>(params) -> R`; a constructor or a destructor without `function` and `this` (2026-12-05)
    const bool special = f.isMethod && (f.name == "Init" || f.name == "Cleanup");
    if (!special) s += "function ";
    s += (owner.empty() ? "" : owner + ".") + (f.isMethod ? MemberWord(f.name) : f.name) + TypeParams(f.typeParams) + "(";
    bool first = true;
    if (f.isMethod && !special && f.thisMode != ParamMode::Read) {
        s += ModeWord(f.thisMode) + "this";
        first = false;
    }
    for (const Param& p : f.params) {
        if (!first) s += ", ";
        first = false;
        s += ModeWord(p.mode) + TypeRefText(p.type.get()) + " " + p.name;
    }
    if (f.variadic) s += ", ...";  // a C function's further arguments (design note 40)
    s += ")";
    if (f.result) s += std::string(" -> ") + (f.refResult ? "ref " : "") + TypeRefText(f.result.get());
    if (f.errorType) s += " throws " + TypeRefText(f.errorType.get());  // design note 35
    return s;
}

// `public double Area { get set }` (design note 75).
std::string PropertyText(const PropertyDecl& p) {
    return std::string(p.visWritten ? std::string(VisibilityWord(p.vis)) + " " : "") + TypeRefText(p.type.get()) + " " + p.name +
           " {" + (p.hasGet ? " get" : "") + (p.hasSet ? " set" : "") + " }";
}

// "struct", "class" or "shareable class" (design note 38).
std::string StructWord(const StructDecl& d) { return d.isShareable ? "shareable class" : d.isClass ? "class" : "struct"; }

std::string StructText(const StructDecl& d) {
    std::string s = (d.isPublic ? "public " : "") + StructWord(d) + " " + d.name + TypeParams(d.typeParams) + " {";
    for (const FieldDecl& f : d.fields)
        s += "\n    " + std::string(f.visWritten ? std::string(VisibilityWord(f.vis)) + " " : "") + (f.isWeak ? "weak " : "") +
             TypeRefText(f.type.get()) + " " + f.name;
    for (const PropertyDecl& p : d.props) s += "\n    " + PropertyText(p);  // design note 75
    return s + (d.fields.empty() && d.props.empty() ? "}" : "\n}");
}

std::string VariantText(const EnumDecl& e, const VariantDecl& v) {
    std::string s = e.name + "." + v.name;
    if (!v.fields.empty()) {
        s += "(";
        for (std::size_t i = 0; i < v.fields.size(); ++i)
            s += (i ? ", " : "") + TypeRefText(v.fields[i].type.get()) + " " + v.fields[i].name;
        s += ")";
    }
    return s;
}

std::string EnumText(const EnumDecl& e) {
    std::string s = (e.isPublic ? "public enum " : "enum ") + e.name + TypeParams(e.typeParams) + " {";
    for (const VariantDecl& v : e.variants) s += "\n    " + VariantText(e, v).substr(e.name.size() + 1);
    return s + (e.variants.empty() ? "}" : "\n}");
}

}  // namespace native
}  // namespace okayscript
