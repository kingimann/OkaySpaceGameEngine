#include "ScriptInternal.hpp"
#include "okay/Core/Utf8.hpp"
#include "okayscript/Lexer.hpp"   // the one OkayScript lexer (its engine dialect), shared with the VM and the native compiler
#include <set>

namespace okay::script {

namespace {

struct ParseError {
    SrcLoc loc;
    std::string msg;
    bool tooDeep = false;   ///< nesting limit: the whole member is skipped, so it's reported once
};

// C# words that aren't part of OkayScript (yet). Using one is an error that says
// so, rather than syntax that is silently skipped.
const std::unordered_map<std::string, const char*>& NotYet() {
    static const std::unordered_map<std::string, const char*> m = {
        {"try", "try / catch isn't supported yet"},
        {"throw", "throw isn't supported yet"},
        {"struct", "structs aren't supported yet"},
        {"interface", "interfaces aren't supported yet"},
        {"readonly", "readonly isn't supported yet: use const for a value that never changes"},
        {"override", "override isn't supported: scripts don't inherit from each other yet"},
        {"virtual", "virtual isn't supported: scripts don't inherit from each other yet"},
        {"abstract", "abstract isn't supported"},
        {"sealed", "sealed isn't supported"},
        {"protected", "protected isn't supported: members are private unless marked public"},
        {"internal", "internal isn't supported: members are private unless marked public"},
        {"async", "async isn't supported"},
        {"await", "await isn't supported"},
        {"yield", "coroutines (yield) aren't supported yet"},
        {"delegate", "delegates aren't supported"},
        {"event", "events aren't supported yet"},
        {"partial", "partial classes aren't supported"},
        {"lock", "lock isn't supported"},
        {"goto", "goto isn't supported"},
    };
    return m;
}

// The same for C# scripts (ECMA-334 names for them), worded "C# feature X isn't supported yet" so a
// pasted Unity script says exactly what to change. Words C# scripts do support (private, protected,
// internal, readonly, yield, partial, sealed) are not here.
const std::unordered_map<std::string, const char*>& CSharpNotYet() {
    static const std::unordered_map<std::string, const char*> m = {
        {"async", "C# feature 'async' isn't supported yet: use a coroutine (IEnumerator and yield return)"},
        {"await", "C# feature 'await' isn't supported yet: use a coroutine (IEnumerator and yield return)"},
        {"lock", "C# feature 'lock' isn't supported yet"},
        {"goto", "C# feature 'goto' isn't supported yet"},
        {"unsafe", "C# feature 'unsafe' isn't supported"},
        {"fixed", "C# feature 'fixed' isn't supported"},
        {"checked", "C# feature 'checked' isn't supported yet"},
        {"unchecked", "C# feature 'unchecked' isn't supported yet"},
        {"operator", "C# feature 'operator' (operator overloading) isn't supported yet"},
        {"implicit", "C# feature 'implicit' (conversion operators) isn't supported yet"},
        {"explicit", "C# feature 'explicit' (conversion operators) isn't supported yet"},
        {"extern", "C# feature 'extern' isn't supported"},
        {"volatile", "C# feature 'volatile' isn't supported"},
        {"record", "C# feature 'record' isn't supported yet: use a class"},
        {"using", "C# feature 'using (...)' blocks aren't supported yet"},
        {"stackalloc", "C# feature 'stackalloc' isn't supported"},
        {"sizeof", "C# feature 'sizeof' isn't supported"},
    };
    return m;
}

// The namespaces a C# script may name with `using`: their types are the engine's own here (the
// script API is the binding table), so the line is accepted and does nothing.
bool KnownCSharpNamespace(const std::string& n) {
    static const char* known[] = {"System", "System.Collections", "System.Collections.Generic", "System.Linq",
                                  "System.Text", "Okay"};
    for (const char* k : known) if (n == k) return true;
    return false;
}

class Parser {
public:
    Parser(const std::vector<Token>& t, Program& p) : toks_(t), prog_(p), cs_(p.CSharp()) {}

    void File() {
        int nsDepth = 0;
        while (!Is(T::End)) {
            std::size_t start = pos_;
            try {
                if (cs_ && IsWord("using")) { CSharpUsing(); continue; }
                if (cs_ && IsWord("namespace")) {
                    ++pos_;
                    Expect(T::Ident, "the namespace's name");
                    while (Match(T::Dot)) Expect(T::Ident, "a name after '.'");
                    if (Match(T::LBrace)) ++nsDepth;
                    else Expect(T::Semicolon, "'{' or ';' after the namespace's name");   // C# 10 file-scoped namespace
                    continue;
                }
                if (IsWord("using")) {
                    Error(Peek().loc, "`using` isn't needed in OkayScript: every engine type is already available. Delete this line");
                    while (!Is(T::Semicolon) && !Is(T::End)) ++pos_;
                    Match(T::Semicolon);
                    continue;
                }
                if (IsWord("namespace")) {
                    Error(Peek().loc, "`namespace` isn't needed in OkayScript. Delete it (and its braces), keep what's inside");
                    ++pos_;
                    while (Is(T::Ident) || Is(T::Dot)) ++pos_;
                    if (Match(T::LBrace)) ++nsDepth; else Match(T::Semicolon);
                    continue;
                }
                if (Is(T::RBrace) && nsDepth > 0) { ++pos_; --nsDepth; continue; }
                if (IsEnumAhead()) { Enum(); continue; }
                if (cs_ && IsDelegateAhead()) { Delegate(); continue; }
                ClassDecl c = Class();
                prog_.classes.push_back(std::move(c));
            } catch (const ParseError& e) {
                Error(e.loc, e.msg);
                SyncTopLevel(start);
            }
        }
    }

private:
    const std::vector<Token>& toks_;
    Program& prog_;
    std::size_t pos_ = 0;
    const bool cs_;   ///< reading C# (Dialect::CSharp)

    // using UnityEngine;  using System.Collections.Generic;  (C#)
    void CSharpUsing() {
        const SrcLoc at = Peek().loc;
        ++pos_;
        if (IsWord("static") || (Is(T::Ident) && Is(T::Assign, 1)))
            throw ParseError{at, "C# feature 'using static' and 'using Name = ...' aren't supported yet: delete this line"};
        if (Is(T::LParen)) throw ParseError{at, "C# feature 'using (...)' blocks aren't supported yet"};
        std::string name = Expect(T::Ident, "a namespace after using").text;
        const SrcLoc nameLoc = toks_[pos_ - 1].loc;
        while (Match(T::Dot)) name += "." + Expect(T::Ident, "a name after '.'").text;
        Expect(T::Semicolon, "';'");
        if (name.rfind("UnityEngine", 0) == 0)
            Error(nameLoc, "'" + name + "' is not part of the OkayEngine API; use 'Okay' (using Okay;)");
        else if (!KnownCSharpNamespace(name))
            prog_.diags.push_back({nameLoc.line, "Namespace '" + name + "' isn't known here: C# scripts reach the engine through "
                                   "Okay (the OkayEngine API). This line does nothing", 1, nameLoc.col});
    }

    const Token& Peek(std::size_t o = 0) const {
        std::size_t i = pos_ + o;
        return i < toks_.size() ? toks_[i] : toks_.back();
    }
    bool Is(T t, std::size_t o = 0) const { return Peek(o).type == t; }
    bool IsWord(const char* w, std::size_t o = 0) const { return Is(T::Ident, o) && Peek(o).text == w; }
    bool Match(T t) { if (Is(t)) { ++pos_; return true; } return false; }
    const Token& Expect(T t, const char* what) {
        if (!Is(t)) {
            std::string got = Is(T::End) ? "the end of the file" : (Peek().text.empty() ? TokenName(Peek().type) : "'" + Peek().text + "'");
            throw ParseError{Peek().loc, std::string("Expected ") + what + " here, not " + got};
        }
        return toks_[pos_++];
    }
    void Error(SrcLoc l, const std::string& m) { prog_.diags.push_back({l.line, m, 0, l.col}); }

    void SyncTopLevel(std::size_t start) {
        if (pos_ == start) ++pos_;
        int depth = 0;
        while (!Is(T::End)) {
            if (Is(T::LBrace)) ++depth;
            else if (Is(T::RBrace)) { if (--depth <= 0) { ++pos_; return; } }
            ++pos_;
        }
    }
    // Skip to the end of the current member / statement after an error.
    void SyncStatement(std::size_t start) {
        if (pos_ == start) ++pos_;
        int depth = 0;
        while (!Is(T::End)) {
            if (Is(T::LBrace)) ++depth;
            else if (Is(T::RBrace)) { if (depth == 0) return; if (--depth == 0) { ++pos_; return; } }
            else if (Is(T::Semicolon) && depth == 0) { ++pos_; return; }
            ++pos_;
        }
    }

    void RejectNotYet() {
        if (Is(T::Ident)) {
            const auto& table = cs_ ? CSharpNotYet() : NotYet();
            auto it = table.find(Peek().text);
            if (it != table.end()) {
                if (cs_ && Peek().text == "using" && !Is(T::LParen, 1)) return;   // `using` lines are File()'s
                throw ParseError{Peek().loc, it->second};
            }
        }
    }

    std::vector<Attribute> Attributes() {
        std::vector<Attribute> out;
        while (Is(T::LBracket)) {
            ++pos_;
            do {
                Attribute a;
                a.loc = Peek().loc;
                a.name = Expect(T::Ident, "an attribute name").text;
                if (cs_) {   // [System.Serializable], [UnityEngine.SerializeField]: the last name counts; "...Attribute" too
                    while (Match(T::Dot)) a.name = Expect(T::Ident, "a name after '.'").text;
                    if (a.name.size() > 9 && a.name.compare(a.name.size() - 9, 9, "Attribute") == 0) a.name.resize(a.name.size() - 9);
                }
                if (Match(T::LParen)) {
                    if (!Is(T::RParen)) do { a.args.push_back(Expression()); } while (Match(T::Comma));
                    Expect(T::RParen, "')'");
                }
                out.push_back(std::move(a));
            } while (Match(T::Comma));
            Expect(T::RBracket, "']'");
        }
        return out;
    }

    // enum Name [: int] { A, B = 5, C }, after any public/private.
    bool IsEnumAhead() const {
        std::size_t o = 0;
        while (Is(T::KwPublic, o) || Is(T::KwPrivate, o) || (cs_ && (IsWord("internal", o) || IsWord("protected", o)))) ++o;
        return IsWord("enum", o) && Is(T::Ident, o + 1);
    }
    void Enum() {
        while (Match(T::KwPublic) || Match(T::KwPrivate) || (cs_ && (IsWord("internal") || IsWord("protected")) && (++pos_, true))) {}
        ++pos_;   // enum
        EnumDecl e;
        e.loc = Peek().loc;
        e.name = Expect(T::Ident, "the enum's name").text;
        if (Is(T::Colon)) {
            if (!cs_ || !(Is(T::KwInt, 1))) throw ParseError{Peek().loc, cs_ ? "C# feature 'enum : type' isn't supported yet: enums are ints, delete the ': type'" : "Enums are always ints: delete the ': type'"};
            pos_ += 2;   // C#: `enum State : int` is what it is anyway
        }
        Expect(T::LBrace, "'{'");
        while (!Is(T::RBrace) && !Is(T::End)) {
            EnumMember m;
            m.loc = Peek().loc;
            m.name = Expect(T::Ident, "a name for the enum value").text;
            if (Match(T::Assign)) m.value = Expression();
            e.members.push_back(std::move(m));
            if (!Match(T::Comma)) break;
        }
        Expect(T::RBrace, "'}' to close the enum");
        Match(T::Semicolon);
        prog_.enums.push_back(std::move(e));
    }

    // { a, b, c } (a trailing comma is fine).
    std::vector<ExprPtr> ArrayItems() {
        std::vector<ExprPtr> items;
        Expect(T::LBrace, "'{'");
        while (!Is(T::RBrace) && !Is(T::End)) {
            if (Is(T::LBrace)) throw ParseError{Peek().loc, "An array inside an array is written new int[] { ... }"};
            items.push_back(Expression());
            if (!Match(T::Comma)) break;
        }
        Expect(T::RBrace, "'}' to close the list");
        return items;
    }
    // `= { ... }` after a field or variable of an array type.
    ExprPtr Initializer() {
        if (!Is(T::LBrace)) return Expression();
        auto e = Make(EK::ArrayLit, Peek().loc);
        e->args = ArrayItems();
        return e;
    }

    // delegate int Op(int a, int b);  (C#, ECMA-334 20: a named function type)
    bool IsDelegateAhead() const {
        std::size_t o = 0;
        while (Is(T::KwPublic, o) || Is(T::KwPrivate, o) || IsWord("internal", o) || IsWord("protected", o)) ++o;
        return IsWord("delegate", o) && (IsTypeStart(o + 1));
    }
    void Delegate() {
        while (Match(T::KwPublic) || Match(T::KwPrivate) || ((IsWord("internal") || IsWord("protected")) && (++pos_, true))) {}
        ++pos_;   // delegate
        Program::DelegateDecl d;
        d.ret = Type(false);
        d.loc = Peek().loc;
        d.name = Expect(T::Ident, "the delegate's name").text;
        if (Is(T::Lt)) throw ParseError{Peek().loc, "C# feature 'generic delegates' isn't supported yet: use Func<...> or Action<...>"};
        d.params = Params();
        Expect(T::Semicolon, "';'");
        prog_.delegateDecls.push_back(std::move(d));
    }

    // class / struct / interface (C#: abstract, static, sealed, partial; generic <T>; : Base, IOne, ITwo; where T : ...).
    ClassDecl Class() {
        Attributes();
        ClassDecl c;
        for (;;) {
            if (Match(T::KwPublic) || Match(T::KwPrivate)) continue;
            // C#: internal / sealed / partial change nothing for a class in one file
            if (cs_ && (IsWord("internal") || IsWord("partial") || IsWord("protected"))) { ++pos_; continue; }
            if (cs_ && IsWord("sealed")) { c.isSealed = true; ++pos_; continue; }
            if (cs_ && IsWord("abstract")) { c.isAbstract = true; ++pos_; continue; }
            if (cs_ && IsWord("static") && (Is(T::KwClass, 1) || IsWord("partial", 1))) { c.isStatic = true; ++pos_; continue; }
            break;
        }
        RejectNotYet();
        if (IsWord("static")) throw ParseError{Peek().loc, "A script class can't be static: it's a component on each object"};
        if (cs_ && IsWord("struct")) { c.isStruct = true; ++pos_; }
        else if (cs_ && IsWord("interface")) { c.isInterface = true; ++pos_; }
        else if (!Is(T::KwClass)) throw ParseError{Peek().loc, cs_ ? "Expected a class, struct or interface here: public class Name : MonoBehaviour { ... }"
                                                               : "Expected a class here: class Name : Behaviour { ... }"};
        else ++pos_;
        c.loc = Peek().loc;
        c.name = Expect(T::Ident, "the class name").text;
        if (cs_ && Is(T::Lt)) c.typeParams = TypeParamList();
        if (Match(T::Colon)) {
            c.baseLoc = Peek().loc;
            if (cs_) {
                do {
                    TypeRef b = Type(false);
                    while (Match(T::Dot)) { b = Type(false); }   // UnityEngine.MonoBehaviour: the last name counts
                    c.bases.push_back(std::move(b));
                } while (Match(T::Comma));
                c.base = c.bases[0].name;
                c.baseLoc = c.bases[0].loc;
            } else {
                c.base = Expect(T::Ident, "the base class (Behaviour)").text;
                if (Is(T::Comma)) throw ParseError{Peek().loc, "A class can only extend one thing (Behaviour)"};
            }
        }
        if (cs_) Constraints(c.constraints);
        Expect(T::LBrace, "'{'");
        while (!Is(T::RBrace) && !Is(T::End)) {
            std::size_t start = pos_;
            try { Member(c); }
            catch (const ParseError& e) {
                Error(e.loc, e.msg);
                if (e.tooDeep) pos_ = start;   // skip the whole member, not just the innermost statement
                SyncStatement(start);
            }
        }
        Expect(T::RBrace, "'}' to close the class");
        Match(T::Semicolon);
        return c;
    }

    // <T, U> after a generic class's or method's name.
    std::vector<std::string> TypeParamList() {
        std::vector<std::string> out;
        Expect(T::Lt, "'<'");
        do {
            if (IsWord("in") || IsWord("out")) throw ParseError{Peek().loc, "C# feature 'in / out type parameters' isn't supported yet: delete '" + Peek().text + "'"};
            out.push_back(Expect(T::Ident, "a type parameter name, like T").text);
        } while (Match(T::Comma));
        Expect(T::Gt, "'>'");
        return out;
    }
    // where T : IShape, new()   (any number of where lines)
    void Constraints(std::vector<std::pair<std::string, TypeRef>>& out) {
        while (IsWord("where")) {
            ++pos_;
            const std::string tp = Expect(T::Ident, "a type parameter after where").text;
            Expect(T::Colon, "':' after the type parameter");
            do {
                TypeRef t;
                t.loc = Peek().loc;
                if (Is(T::KwClass)) { ++pos_; t.name = "class"; }
                else if (Is(T::KwNew)) { ++pos_; Expect(T::LParen, "'('"); Expect(T::RParen, "')'"); t.name = "new()"; }
                else if (IsWord("struct")) { ++pos_; t.name = "struct"; }
                else t = Type(false);
                out.emplace_back(tp, std::move(t));
            } while (Match(T::Comma));
        }
    }

    bool IsTypeStart(std::size_t o = 0) const {
        switch (Peek(o).type) {
            case T::KwInt: case T::KwFloat: case T::KwBool: case T::KwString: case T::KwVoid: case T::Ident: return true;
            default: return false;
        }
    }

    TypeRef Type(bool allowVar) {
        TypeRef t;
        t.loc = Peek().loc;
        switch (Peek().type) {
            case T::KwInt: t.name = "int"; break;
            case T::KwFloat: t.name = "float"; break;
            case T::KwBool: t.name = "bool"; break;
            case T::KwString: t.name = "string"; break;
            case T::KwVoid: t.name = "void"; break;
            case T::KwVar:
                if (!allowVar) throw ParseError{Peek().loc, "`var` only works for local variables inside a method: write the type here"};
                t.name = "var"; break;
            case T::Ident: t.name = Peek().text; break;
            default: throw ParseError{Peek().loc, "Expected a type (int, float, bool, string, Vector3, GameObject, ...)"};
        }
        ++pos_;
        if (Is(T::Lt)) {   // List<int>, Dictionary<string, List<int>>
            NestGuard guard(nesting_, Peek().loc, "type");
            ++pos_;
            do { t.args.push_back(Type(false)); } while (Match(T::Comma));
            Expect(T::Gt, "'>'");
        }
        for (;;) {
            if (Is(T::LBracket) && Is(T::Comma, 1))
                throw ParseError{Peek(1).loc, "Multi-dimensional arrays (" + t.name + "[,]) aren't supported: use an array of arrays, " + t.name + "[][]"};
            if (!(Is(T::LBracket) && Is(T::RBracket, 1))) break;
            pos_ += 2;
            if (++t.rank > 32) throw ParseError{t.loc, "Too many [] in this type"};
        }
        if (Is(T::Question)) throw ParseError{Peek().loc, "Nullable types (" + t.name + "?) aren't supported"};
        return t;
    }

    // ( params ): C# adds out / ref / params and default values (ECMA-334 15.6.2).
    std::vector<Param> Params() {
        std::vector<Param> out;
        Expect(T::LParen, "'('");
        if (!Is(T::RParen)) {
            do {
                Attributes();
                Param p;
                if (cs_ && (IsWord("in") || IsWord("this")) && !Is(T::Comma, 1) && !Is(T::RParen, 1))
                    throw ParseError{Peek().loc, "C# feature '" + Peek().text + "' parameters isn't supported yet"};
                if (cs_ && IsWord("out") && IsTypeStart(1)) { p.isOut = true; ++pos_; }
                else if (cs_ && IsWord("ref") && IsTypeStart(1)) { p.isRef = true; ++pos_; }
                else if (cs_ && IsWord("params") && IsTypeStart(1)) { p.isParams = true; ++pos_; }
                p.type = Type(false);
                p.loc = Peek().loc;
                p.name = Expect(T::Ident, "a parameter name").text;
                if (Is(T::Assign)) {
                    if (!cs_) throw ParseError{Peek().loc, "Default parameter values aren't supported yet"};
                    ++pos_;
                    p.def = Expression();   // C#: an optional parameter (int count = 1)
                }
                out.push_back(std::move(p));
            } while (Match(T::Comma));
        }
        Expect(T::RParen, "')'");
        return out;
    }

    void Member(ClassDecl& c) {
        std::vector<Attribute> attrs = Attributes();
        bool isPublic = false, isConst = false, isStatic = false, isReadonly = false, isProtected = false;
        bool isVirtual = false, isOverride = false, isAbstract = false, isSealed = false, isEvent = false;
        SrcLoc staticLoc;
        for (;;) {
            if (Match(T::KwPublic)) { isPublic = true; continue; }
            if (cs_ && IsWord("protected")) { isProtected = true; ++pos_; continue; }
            if (cs_ && (Is(T::KwPrivate) || IsWord("internal"))) { if (IsWord("internal")) isPublic = true; ++pos_; continue; }   // C#: internal is public within one game
            if (cs_ && IsWord("readonly")) { isReadonly = true; ++pos_; continue; }
            if (cs_ && IsWord("virtual")) { isVirtual = true; ++pos_; continue; }
            if (cs_ && IsWord("override")) { isOverride = true; ++pos_; continue; }
            if (cs_ && IsWord("abstract")) { isAbstract = true; ++pos_; continue; }
            if (cs_ && IsWord("sealed")) { isSealed = true; ++pos_; continue; }
            if (cs_ && IsWord("event") && IsTypeStart(1)) { isEvent = true; ++pos_; continue; }
            if (cs_ && Is(T::KwNew) && IsTypeStart(1)) { ++pos_; continue; }   // `new` hiding a base member: the member is its own
            if (Is(T::KwPrivate)) {
                Error(Peek().loc, "`private` is already the default (only `public` fields show in the Inspector). Delete it");
                ++pos_; continue;
            }
            if (Match(T::KwConst)) { isConst = true; continue; }
            if (IsWord("static")) { isStatic = true; staticLoc = Peek().loc; ++pos_; continue; }
            break;
        }
        if (c.isInterface) { isPublic = true; }   // ECMA-334 18.4: interface members are public
        if (IsWord("enum") && Is(T::Ident, 1)) {
            if (isConst) throw ParseError{Peek().loc, "An enum can't be const (its values already are)"};
            if (!attrs.empty()) Error(attrs[0].loc, "Attributes only work on fields");
            Enum();
            return;
        }
        if (cs_ && IsWord("delegate") && IsTypeStart(1)) { Delegate(); return; }
        if (isStatic && isConst) Error(staticLoc, "A const is already shared: delete `static`");
        RejectNotYet();
        if (cs_ && (Is(T::KwClass) || IsWord("sealed") || IsWord("partial") || IsWord("abstract") ||
                    ((IsWord("struct") || IsWord("interface")) && Is(T::Ident, 1)))) {   // C#: a class inside a class is a class of the file
            NestGuard guard(stmtNesting_, Peek().loc, "class");
            if (isStatic) { --pos_; while (!IsWord("static")) --pos_; }   // Class() reads `static class` itself
            ClassDecl inner = Class();
            prog_.classes.push_back(std::move(inner));
            return;
        }
        if (Is(T::KwClass)) throw ParseError{Peek().loc, "Classes inside classes aren't supported"};
        if (cs_ && Is(T::Ident) && Peek().text == "~" ) throw ParseError{Peek().loc, "C# feature 'finalizers' isn't supported"};
        // A constructor, Name(...), is a void method named after its class.
        const bool isCtor = Is(T::Ident) && Peek().text == c.name && Is(T::LParen, 1);
        TypeRef type;
        if (isCtor) { type.name = "void"; type.loc = Peek().loc; }
        else type = Type(false);
        SrcLoc nameLoc = Peek().loc;
        if (cs_ && Is(T::KwThis) && Is(T::LBracket, 1)) throw ParseError{Peek().loc, "C# feature 'indexers' (this[...]) isn't supported yet: use a method, like Get(int i)"};
        if (cs_ && IsWord("operator", 0)) throw ParseError{Peek().loc, "C# feature 'operator' (operator overloading) isn't supported yet"};   // int operator +(..)
        std::string name = Expect(T::Ident, "a name").text;
        if (cs_ && IsWord("operator", 0)) throw ParseError{Peek().loc, "C# feature 'operator' (operator overloading) isn't supported yet"};
        std::vector<std::string> methodTypeParams;
        if (cs_ && Is(T::Lt)) methodTypeParams = TypeParamList();
        if (cs_ && !Is(T::LParen) && (Is(T::LBrace) || Is(T::Arrow))) {   // a property
            if (isConst) throw ParseError{nameLoc, "A property can't be const"};
            Property(c, std::move(attrs), type, name, nameLoc, isPublic, isStatic, isAbstract || c.isInterface,
                     isVirtual, isOverride, isProtected);
            return;
        }
        if (Is(T::LParen)) {
            if (isConst) throw ParseError{nameLoc, "Methods can't be const"};
            if (!attrs.empty()) Error(attrs[0].loc, "Attributes only work on fields");
            MethodDecl m;
            m.isPublic = isPublic; m.isStatic = isStatic; m.isCtor = isCtor; m.ret = type; m.name = name; m.loc = nameLoc;
            m.isProtected = isProtected; m.isVirtual = isVirtual; m.isOverride = isOverride; m.isSealed = isSealed;
            m.isAbstract = isAbstract || (c.isInterface && !isStatic);
            m.typeParams = std::move(methodTypeParams);
            m.params = Params();
            if (cs_ && isCtor && Match(T::Colon)) {   // : base(...) / : this(...)
                m.ctorInitLoc = Peek().loc;
                if (IsWord("base")) m.ctorInit = 1;
                else if (Is(T::KwThis)) m.ctorInit = 2;
                else throw ParseError{Peek().loc, "Expected base(...) or this(...) after ':'"};
                ++pos_;
                m.ctorArgs = Args();
            }
            if (cs_ && IsWord("where")) {
                std::vector<std::pair<std::string, TypeRef>> cons;
                Constraints(cons);
                for (auto& x : cons) c.constraints.push_back(std::move(x));   // checked with the method's type parameters
            }
            if (cs_ && Is(T::Arrow)) {   // void Jump() => y += 1;  int Twice(int x) => x * 2;
                m.body = ArrowBody(type.name == "void" || isCtor);
                Expect(T::Semicolon, "';'");
            } else if (cs_ && Is(T::Semicolon)) {   // abstract and interface methods have no body
                if (!m.isAbstract) throw ParseError{Peek().loc, "C# feature 'methods without a body' (extern, partial) isn't supported: give " + name + " a body { ... }, or make it abstract"};
                ++pos_;
            } else {
                if (Is(T::Assign) || IsWord("where")) throw ParseError{Peek().loc, "Expected the method body { ... }"};
                m.body = Block();
            }
            c.methods.push_back(std::move(m));
            return;
        }
        if (!methodTypeParams.empty()) throw ParseError{nameLoc, "Only methods and classes take <type parameters>"};
        if (Is(T::LBrace)) throw ParseError{Peek().loc, "Properties ({ get; set; }) aren't supported yet: use a field"};
        if (type.name == "void") throw ParseError{type.loc, "A field can't be void"};
        if (c.isInterface && !isStatic && !isConst) throw ParseError{nameLoc, "An interface can't have fields: use a property, " + type.name + " " + name + " { get; }"};
        for (;;) {
            FieldDecl f;
            f.attrs = std::move(attrs); attrs.clear();
            f.isPublic = isPublic; f.isConst = isConst; f.isStatic = isStatic && !isConst; f.type = type; f.name = name; f.loc = nameLoc;
            f.isReadonly = isReadonly;
            f.isProtected = isProtected;
            f.isEvent = isEvent;
            if (Match(T::Assign)) f.init = Initializer();
            else if (isConst) throw ParseError{nameLoc, "A const needs a value: const " + type.name + " " + name + " = ...;"};
            c.fields.push_back(std::move(f));
            if (!Match(T::Comma)) break;
            nameLoc = Peek().loc;
            name = Expect(T::Ident, "a name").text;
        }
        Expect(T::Semicolon, "';'");
    }

    // `=> expr`: a method or accessor body of one expression (C#): `return expr;`, or the expression
    // as a statement when nothing is returned.
    std::unique_ptr<Stmt> ArrowBody(bool isVoid) {
        const SrcLoc at = Expect(T::Arrow, "'=>'").loc;
        auto st = std::make_unique<Stmt>();
        st->loc = Peek().loc;
        st->kind = isVoid ? SK::Expr : SK::Return;
        st->expr = Expression();
        auto b = std::make_unique<Stmt>();
        b->kind = SK::Block;
        b->loc = at;
        b->body.push_back(std::move(st));
        return b;
    }

    // C# properties (ECMA-334 15.7): `{ get; set; }` and `{ get; private set; }` (auto-properties, a
    // field underneath), `=> expr`, and `{ get { ... } set { ... } }` / `{ get => ...; set => ...; }`
    // (methods get_Name and set_Name with the parameter `value`).
    void Property(ClassDecl& c, std::vector<Attribute> attrs, const TypeRef& type, const std::string& name, SrcLoc nameLoc,
                  bool isPublic, bool isStatic, bool isAbstract = false, bool isVirtual = false, bool isOverride = false,
                  bool isProtected = false) {
        if (type.name == "void") throw ParseError{type.loc, "A property can't be void"};
        auto accessor = [&](const char* kind, bool isVoid, std::unique_ptr<Stmt> body) {
            MethodDecl m;
            m.isPublic = isPublic; m.isStatic = isStatic;
            m.isAbstract = isAbstract; m.isVirtual = isVirtual; m.isOverride = isOverride; m.isProtected = isProtected;
            m.ret = isVoid ? TypeRef{"void", {}, 0, type.loc} : type;
            m.name = std::string(kind) + "_" + name;
            m.loc = nameLoc;
            m.called = true;   // reached through the property's name
            if (isVoid) { Param p; p.type = type; p.name = "value"; p.loc = nameLoc; m.params.push_back(std::move(p)); }
            m.body = std::move(body);
            c.methods.push_back(std::move(m));
            return (int)c.methods.size() - 1;
        };
        PropertyDecl pd;
        pd.name = name; pd.loc = nameLoc; pd.isPublic = isPublic; pd.isStatic = isStatic;
        if (Is(T::Arrow)) {   // Name => expr;
            pd.getter = accessor("get", false, ArrowBody(false));
            Expect(T::Semicolon, "';'");
            c.props.push_back(std::move(pd));
            return;
        }
        Expect(T::LBrace, "'{'");
        bool hasGet = false, hasSet = false, autoGet = false, autoSet = false, setPrivate = false;
        std::unique_ptr<Stmt> getBody, setBody;
        SrcLoc accLoc = Peek().loc;
        while (!Is(T::RBrace) && !Is(T::End)) {
            bool priv = false;
            accLoc = Peek().loc;
            while (Is(T::KwPrivate) || IsWord("protected") || IsWord("internal")) { priv = true; ++pos_; }
            if (IsWord("init")) throw ParseError{Peek().loc, "C# feature 'init' accessors isn't supported yet: use set"};
            const bool isGet = IsWord("get"), isSet = IsWord("set");
            if (!isGet && !isSet) throw ParseError{Peek().loc, "Expected get or set inside the property's { }"};
            if ((isGet && hasGet) || (isSet && hasSet)) throw ParseError{Peek().loc, std::string("This property already has a ") + (isGet ? "get" : "set")};
            ++pos_;
            std::unique_ptr<Stmt> body;
            if (Match(T::Semicolon)) {}
            else if (Is(T::Arrow)) { body = ArrowBody(isSet); Expect(T::Semicolon, "';'"); }
            else body = Block();
            if (isGet) { hasGet = true; autoGet = !body; getBody = std::move(body); if (priv) throw ParseError{accLoc, "Make the set private, not the get"}; }
            else { hasSet = true; autoSet = !body; setBody = std::move(body); setPrivate = priv; }
        }
        Expect(T::RBrace, "'}' to close the property");
        if (!hasGet) throw ParseError{nameLoc, "C# feature 'set-only properties' isn't supported yet: add a get"};
        if (isAbstract) {   // an interface's or abstract class's property: accessors without code, the classes give them
            if (!autoGet || (hasSet && !autoSet)) throw ParseError{nameLoc, "An abstract or interface property has no code: { get; set; }"};
            if (Is(T::Assign)) throw ParseError{Peek().loc, "An abstract or interface property can't have a starting value"};
            pd.getter = accessor("get", false, nullptr);
            if (hasSet) pd.setter = accessor("set", true, nullptr);
            pd.setterPrivate = setPrivate;
            c.props.push_back(std::move(pd));
            return;
        }
        if (autoGet && (!hasSet || autoSet) && (isVirtual || isOverride)) {   // a virtual auto-property: a hidden field and accessors
            FieldDecl f;
            f.isStatic = isStatic; f.type = type; f.name = "<" + name + ">"; f.loc = nameLoc;
            f.isProperty = true;
            if (Match(T::Assign)) { f.init = Initializer(); Expect(T::Semicolon, "';'"); }
            c.fields.push_back(std::move(f));
            auto read = std::make_unique<Expr>(); read->kind = EK::Name; read->loc = nameLoc; read->name = "<" + name + ">";
            auto ret = std::make_unique<Stmt>(); ret->kind = SK::Return; ret->loc = nameLoc; ret->expr = std::move(read);
            auto gb = std::make_unique<Stmt>(); gb->kind = SK::Block; gb->loc = nameLoc; gb->body.push_back(std::move(ret));
            pd.getter = accessor("get", false, std::move(gb));
            if (hasSet) {
                auto lhs = std::make_unique<Expr>(); lhs->kind = EK::Name; lhs->loc = nameLoc; lhs->name = "<" + name + ">";
                auto val = std::make_unique<Expr>(); val->kind = EK::Name; val->loc = nameLoc; val->name = "value";
                auto as = std::make_unique<Expr>(); as->kind = EK::Assign; as->loc = nameLoc; as->op = T::Assign;
                as->lhs = std::move(lhs); as->rhs = std::move(val);
                auto st = std::make_unique<Stmt>(); st->kind = SK::Expr; st->loc = nameLoc; st->expr = std::move(as);
                auto sb = std::make_unique<Stmt>(); sb->kind = SK::Block; sb->loc = nameLoc; sb->body.push_back(std::move(st));
                pd.setter = accessor("set", true, std::move(sb));
            }
            pd.setterPrivate = setPrivate;
            c.props.push_back(std::move(pd));
            return;
        }
        if (autoGet && (!hasSet || autoSet)) {   // an auto-property: a field the Inspector doesn't show
            FieldDecl f;
            f.attrs = std::move(attrs);
            f.isPublic = isPublic; f.isStatic = isStatic; f.type = type; f.name = name; f.loc = nameLoc;
            f.isProperty = true;
            f.isProtected = isProtected;
            f.isReadonly = !hasSet;
            f.setterPrivate = setPrivate;
            if (Match(T::Assign)) { f.init = Initializer(); Expect(T::Semicolon, "';'"); }
            c.fields.push_back(std::move(f));
            return;
        }
        if (autoGet || (hasSet && autoSet))
            throw ParseError{accLoc, "A property needs code for both get and set, or for neither ({ get; set; })"};
        if (Is(T::Assign)) throw ParseError{Peek().loc, "Only a { get; set; } property can have a starting value"};
        if (!attrs.empty()) prog_.diags.push_back({attrs[0].loc.line, "Attributes on a property with code do nothing (the Inspector shows fields)", 1, attrs[0].loc.col});
        pd.getter = accessor("get", false, std::move(getBody));
        if (hasSet) pd.setter = accessor("set", true, std::move(setBody));
        pd.setterPrivate = setPrivate;
        c.props.push_back(std::move(pd));
    }

    // ---- Statements ----
    std::unique_ptr<Stmt> Block() {
        auto b = std::make_unique<Stmt>();
        b->kind = SK::Block;
        b->loc = Expect(T::LBrace, "'{'").loc;
        while (!Is(T::RBrace) && !Is(T::End)) {
            std::size_t start = pos_;
            try { b->body.push_back(Statement()); }
            catch (const ParseError& e) { if (e.tooDeep) throw; Error(e.loc, e.msg); SyncStatement(start); }
        }
        Expect(T::RBrace, "'}'");
        return b;
    }

    // When a type (Name, Name<...> with nested type arguments, then any []) starts
    // here, the offset just after it; otherwise 0.
    std::size_t TypeEndAhead() const {
        std::size_t o = 1;
        if (Is(T::Lt, o)) {
            for (int depth = 0;; ++o) {
                if (Is(T::Lt, o)) ++depth;
                else if (Is(T::Gt, o)) { if (--depth == 0) { ++o; break; } }
                else if (!IsTypeStart(o) && !Is(T::Comma, o) && !Is(T::LBracket, o) && !Is(T::RBracket, o)) return 0;
            }
        }
        while (Is(T::LBracket, o) && Is(T::RBracket, o + 1)) o += 2;
        return o;
    }

    bool IsLocalDeclStart() const {
        switch (Peek().type) {
            case T::KwInt: case T::KwFloat: case T::KwBool: case T::KwString: return !(cs_ && Is(T::Dot, 1));   // C#: int.Parse(...);
            case T::KwVar: case T::KwConst: return true;
            case T::Ident: {
                const std::size_t end = TypeEndAhead();
                return (end > 0 && Is(T::Ident, end)) || (Is(T::LBracket, 1) && Is(T::Comma, 2));
            }
            default: return false;
        }
    }

    std::unique_ptr<Stmt> LocalDeclStmt() {
        auto s = std::make_unique<Stmt>();
        s->kind = SK::Local;
        s->loc = Peek().loc;
        if (Is(T::KwConst)) throw ParseError{Peek().loc, cs_ ? "C# feature 'local const' isn't supported yet: use a const field" : "const only works on fields"};
        TypeRef type = Type(true);
        do {
            LocalDecl d;
            d.type = type;
            d.loc = Peek().loc;
            d.name = Expect(T::Ident, "a variable name").text;
            if (cs_ && (Is(T::LParen) || Is(T::Lt)) && s->locals.empty())
                throw ParseError{Peek().loc, "C# feature 'local functions' isn't supported yet: make " + d.name + " a method of the class"};
            if (Match(T::Assign)) d.init = Initializer();
            else if (type.name == "var") throw ParseError{d.loc, "`var` needs a value to work out its type: var " + d.name + " = ...;"};
            s->locals.push_back(std::move(d));
        } while (Match(T::Comma));
        return s;
    }

    std::unique_ptr<Stmt> Statement() {
        if (cs_ && IsWord("yield") && (Is(T::KwReturn, 1) || Is(T::KwBreak, 1))) {   // C# iterators (ECMA-334 13.15)
            auto s = std::make_unique<Stmt>();
            s->loc = Peek().loc;
            s->yields = true;
            pos_ += 1;
            if (Match(T::KwReturn)) {
                s->kind = SK::Yield;
                s->expr = Expression();
            } else {
                ++pos_;
                s->kind = SK::YieldBreak;
            }
            Expect(T::Semicolon, "';'");
            return s;
        }
        RejectNotYet();
        if (IsWord("static") && IsTypeStart(1))
            throw ParseError{Peek().loc, "static only works on fields and methods, not on a variable inside a method"};
        SrcLoc loc = Peek().loc;
        NestGuard guard(stmtNesting_, loc, "code");   // blocks, ifs, loops and switches recurse here
        if (cs_ && IsWord("try") && Is(T::LBrace, 1)) {   // ECMA-334 13.11: try { } catch (T e) { } finally { }
            ++pos_;
            auto s = std::make_unique<Stmt>(); s->kind = SK::Try; s->loc = loc;
            s->then = Block();
            while (IsWord("catch")) {
                CatchClause c;
                c.loc = Peek().loc;
                ++pos_;
                if (Match(T::LParen)) {
                    c.type = Type(false);
                    if (Is(T::Ident)) { c.nameLoc = Peek().loc; c.name = Peek().text; ++pos_; }
                    Expect(T::RParen, "')'");
                }
                if (IsWord("when")) throw ParseError{Peek().loc, "C# feature 'catch ... when' isn't supported yet: use an if inside the catch"};
                c.body = Block();
                s->catches.push_back(std::move(c));
            }
            if (IsWord("finally")) { ++pos_; s->otherwise = Block(); }
            if (s->catches.empty() && !s->otherwise) throw ParseError{Peek().loc, "A try needs a catch or a finally after it"};
            return s;
        }
        if (cs_ && IsWord("throw") && !Is(T::Assign, 1) && !Is(T::Dot, 1)) {   // throw new X("..."); or throw; inside a catch
            ++pos_;
            auto s = std::make_unique<Stmt>(); s->kind = SK::Throw; s->loc = loc;
            if (!Is(T::Semicolon)) s->expr = Expression();
            Expect(T::Semicolon, "';'");
            return s;
        }
        if (Is(T::LBrace)) return Block();
        if (Match(T::Semicolon)) throw ParseError{loc, "An empty statement does nothing. Delete the extra ';'"};
        if (Match(T::KwIf)) {
            auto s = std::make_unique<Stmt>(); s->kind = SK::If; s->loc = loc;
            Expect(T::LParen, "'(' after if");
            s->expr = Expression();
            Expect(T::RParen, "')'");
            s->then = Statement();
            if (Match(T::KwElse)) s->otherwise = Statement();
            return s;
        }
        if (Match(T::KwWhile)) {
            auto s = std::make_unique<Stmt>(); s->kind = SK::While; s->loc = loc;
            Expect(T::LParen, "'(' after while");
            s->expr = Expression();
            Expect(T::RParen, "')'");
            s->loopBody = Statement();
            return s;
        }
        if (Match(T::KwFor)) {
            auto s = std::make_unique<Stmt>(); s->kind = SK::For; s->loc = loc;
            Expect(T::LParen, "'(' after for");
            if (!Is(T::Semicolon)) {
                if (IsLocalDeclStart()) s->init = LocalDeclStmt();
                else {
                    auto e = std::make_unique<Stmt>(); e->kind = SK::Expr; e->loc = Peek().loc;
                    e->expr = Expression();
                    s->init = std::move(e);
                }
            }
            Expect(T::Semicolon, "';'");
            if (!Is(T::Semicolon)) s->expr = Expression();
            Expect(T::Semicolon, "';'");
            if (!Is(T::RParen)) do { s->step.push_back(Expression()); } while (Match(T::Comma));
            Expect(T::RParen, "')'");
            s->loopBody = Statement();
            return s;
        }
        if (IsWord("switch") && Is(T::LParen, 1)) return Switch();
        if (IsWord("do") && IsDoBodyAhead()) {   // do { ... } while (cond);
            ++pos_;
            auto s = std::make_unique<Stmt>(); s->kind = SK::DoWhile; s->loc = loc;
            s->loopBody = Statement();
            if (!Match(T::KwWhile)) throw ParseError{Peek().loc, "Expected while (...); after the do body"};
            Expect(T::LParen, "'(' after while");
            s->expr = Expression();
            Expect(T::RParen, "')'");
            Expect(T::Semicolon, "';'");
            return s;
        }
        if (IsWord("foreach") && Is(T::LParen, 1)) {
            ++pos_;
            auto s = std::make_unique<Stmt>(); s->kind = SK::Foreach; s->loc = loc;
            Expect(T::LParen, "'(' after foreach");
            LocalDecl d;
            d.type = Type(true);
            d.loc = Peek().loc;
            d.name = Expect(T::Ident, "the loop variable's name").text;
            if (!IsWord("in")) throw ParseError{Peek().loc, "Expected 'in' here: foreach (var item in items)"};
            ++pos_;
            s->expr = Expression();
            Expect(T::RParen, "')'");
            s->locals.push_back(std::move(d));
            s->loopBody = Statement();
            return s;
        }
        if (Match(T::KwReturn)) {
            auto s = std::make_unique<Stmt>(); s->kind = SK::Return; s->loc = loc;
            if (!Is(T::Semicolon)) s->expr = Expression();
            Expect(T::Semicolon, "';'");
            return s;
        }
        if (Match(T::KwBreak)) { Expect(T::Semicolon, "';'"); auto s = std::make_unique<Stmt>(); s->kind = SK::Break; s->loc = loc; return s; }
        if (Match(T::KwContinue)) { Expect(T::Semicolon, "';'"); auto s = std::make_unique<Stmt>(); s->kind = SK::Continue; s->loc = loc; return s; }
        if (Is(T::KwElse)) throw ParseError{loc, "This else has no if before it"};
        if (IsLocalDeclStart()) {
            auto s = LocalDeclStmt();
            Expect(T::Semicolon, "';'");
            return s;
        }
        auto s = std::make_unique<Stmt>(); s->kind = SK::Expr; s->loc = loc;
        s->expr = Expression();
        Expect(T::Semicolon, "';'");
        return s;
    }

    // `do` starts a do / while unless it's a variable called do (do = 1; do++; do.x).
    bool IsDoBodyAhead() const {
        switch (Peek(1).type) {
            case T::Assign: case T::PlusEq: case T::MinusEq: case T::StarEq: case T::SlashEq: case T::PercentEq:
            case T::PlusPlus: case T::MinusMinus: case T::Dot: case T::LBracket: case T::LParen: case T::Semicolon:
            case T::QuestionQuestionEq: case T::QuestionDot:
                return false;
            default: return true;
        }
    }
    bool IsCaseLabel() const { return IsWord("case") || (IsWord("default") && Is(T::Colon, 1)); }
    // switch (x) { case 1: case 2: ... break; default: ... break; }
    std::unique_ptr<Stmt> Switch() {
        auto s = std::make_unique<Stmt>(); s->kind = SK::Switch; s->loc = Peek().loc;
        ++pos_;
        Expect(T::LParen, "'(' after switch");
        s->expr = Expression();
        Expect(T::RParen, "')'");
        Expect(T::LBrace, "'{' to start the switch's cases");
        while (!Is(T::RBrace) && !Is(T::End)) {
            if (!IsCaseLabel()) {
                Error(Peek().loc, "Expected case or default here: switch (x) { case 1: ... break; }");
                SyncStatement(pos_);
                continue;
            }
            SwitchSection sec;
            sec.loc = Peek().loc;
            while (IsCaseLabel()) {
                SrcLoc l = Peek().loc;
                if (IsWord("default")) {
                    if (sec.isDefault) Error(l, "A switch has only one default");
                    sec.isDefault = true; sec.defaultLoc = l;
                    pos_ += 2;
                    continue;
                }
                ++pos_;
                std::size_t start = pos_;
                try {
                    ExprPtr v = Expression();
                    if (IsWord("when")) throw ParseError{Peek().loc, "case ... when isn't supported yet: use an if inside the case"};
                    Expect(T::Colon, "':' after the case value");
                    sec.labels.push_back(std::move(v));
                    sec.labelLocs.push_back(l);
                } catch (const ParseError& e) {
                    if (e.tooDeep) throw;
                    Error(e.loc, e.msg);
                    while (!Is(T::Colon) && !Is(T::RBrace) && !Is(T::End) && pos_ >= start) ++pos_;
                    Match(T::Colon);
                }
            }
            while (!Is(T::RBrace) && !Is(T::End) && !IsCaseLabel()) {
                std::size_t start = pos_;
                try { sec.body.push_back(Statement()); }
                catch (const ParseError& e) { if (e.tooDeep) throw; Error(e.loc, e.msg); SyncStatement(start); }
            }
            s->sections.push_back(std::move(sec));
        }
        Expect(T::RBrace, "'}' to close the switch");
        return s;
    }

    // ---- Expressions ----
    ExprPtr Make(EK k, SrcLoc l) { auto e = std::make_unique<Expr>(); e->kind = k; e->loc = l; return e; }

    ExprPtr Expression() {
        if (nesting_ == 0) operators_ = 0;   // a new top-level expression
        return Assignment();
    }

    // Expressions nest by recursion, so cap how deep they go: thousands of '('
    // or '-' would otherwise overflow the stack instead of giving an error.
    static constexpr int kMaxNesting = 256;
    int nesting_ = 0;
    // a + b + ... parses in a loop but builds a tree as deep as it is long, which
    // checking, running and freeing walk recursively: cap the operators too.
    static constexpr int kMaxOperators = 1000;
    int operators_ = 0;
    int stmtNesting_ = 0;
    struct NestGuard {
        int& n;
        NestGuard(int& d, SrcLoc l, const char* what = "expression") : n(d) {
            if (++n > kMaxNesting) { --n; throw ParseError{l, std::string("This ") + what + " is nested too deeply", true}; }
        }
        ~NestGuard() { --n; }
    };

    // x =>, () =>, (a, b) =>
    bool IsLambdaAhead() const {
        if (Is(T::Ident)) return Is(T::Arrow, 1);
        if (!Is(T::LParen)) return false;
        std::size_t o = 1;
        if (!Is(T::RParen, o)) {
            for (;;) {
                if (!Is(T::Ident, o)) return false;
                ++o;
                if (Is(T::RParen, o)) break;
                if (!Is(T::Comma, o)) return false;
                ++o;
            }
        }
        return Is(T::Arrow, o + 1);
    }
    ExprPtr Lambda() {
        auto e = Make(EK::Lambda, Peek().loc);
        e->lambda = std::make_unique<LambdaDecl>();
        auto param = [&] {
            Param p;
            p.loc = Peek().loc;
            p.name = Expect(T::Ident, "a parameter name").text;
            e->lambda->params.push_back(std::move(p));
        };
        if (Match(T::LParen)) {
            if (!Is(T::RParen)) do { param(); } while (Match(T::Comma));
            Expect(T::RParen, "')'");
        } else {
            param();
        }
        Expect(T::Arrow, "'=>'");
        if (Is(T::LBrace)) {
            NestGuard guard(stmtNesting_, Peek().loc, "code");
            e->lambda->body = Block();
        } else {
            e->lambda->value = Assignment();
        }
        return e;
    }

    ExprPtr Assignment() {
        NestGuard guard(nesting_, Peek().loc);
        if (IsLambdaAhead()) return Lambda();
        ExprPtr lhs = Conditional();
        switch (Peek().type) {
            case T::Assign: case T::PlusEq: case T::MinusEq: case T::StarEq: case T::SlashEq: case T::PercentEq:
            case T::QuestionQuestionEq: {
                auto e = Make(EK::Assign, Peek().loc);
                e->op = Peek().type; ++pos_;
                e->lhs = std::move(lhs);
                e->rhs = Assignment();
                return e;
            }
            default: return lhs;
        }
    }
    // a ?? b ?? c: below || and above ?:, grouping from the right.
    ExprPtr Coalesce() {
        ExprPtr lhs = Binary(0);
        if (!Is(T::QuestionQuestion)) return lhs;
        NestGuard guard(nesting_, Peek().loc);
        auto e = Make(EK::Binary, Peek().loc);
        e->op = T::QuestionQuestion; ++pos_;
        e->lhs = std::move(lhs);
        e->rhs = Coalesce();
        return e;
    }
    ExprPtr Conditional() {
        ExprPtr c = Coalesce();
        if (Is(T::Question)) {
            auto e = Make(EK::Conditional, Peek().loc); ++pos_;
            e->third = std::move(c);
            e->lhs = Expression();
            Expect(T::Colon, "':'");
            e->rhs = Conditional();
            return e;
        }
        return c;
    }
    static int Prec(T t) {
        switch (t) {
            case T::OrOr: return 1; case T::AndAnd: return 2;
            case T::EqEq: case T::NotEq: return 3;
            case T::Lt: case T::Gt: case T::Le: case T::Ge: return 4;
            case T::Plus: case T::Minus: return 5;
            case T::Star: case T::Slash: case T::Percent: return 6;
            default: return -1;
        }
    }
    ExprPtr Binary(int minPrec) {
        ExprPtr lhs = Unary();
        for (;;) {
            if (cs_ && (IsWord("is") || IsWord("as")) && minPrec <= 4) {   // ECMA-334 12.12.12 / 12.12.13: relational level
                auto e = Make(EK::TypeTest, Peek().loc);
                e->sval = Peek().text;
                ++pos_;
                if (e->sval == "is" && IsWord("not")) { e->notPattern = true; ++pos_; }
                if (Match(T::KwNull)) { e->typeArg.name = "null"; e->typeArg.loc = toks_[pos_ - 1].loc; }
                else {
                    if (e->sval == "is" && (Is(T::IntLit) || Is(T::StringLit) || Is(T::FloatLit) || Is(T::KwTrue) || Is(T::KwFalse) || Is(T::Lt) || Is(T::Gt)))
                        throw ParseError{Peek().loc, "C# feature 'constant and relational patterns' isn't supported yet: use == or < here"};
                    e->typeArg = Type(false);
                    while (Match(T::Dot)) e->typeArg = Type(false);
                    if (e->sval == "is" && Is(T::Ident) && !IsWord("is") && !IsWord("as") && !IsWord("and") && !IsWord("or")) {
                        e->name = Peek().text;
                        ++pos_;
                    }
                }
                if (IsWord("and") || IsWord("or")) throw ParseError{Peek().loc, "C# feature 'pattern combinators' (and / or) isn't supported yet: use && and ||"};
                e->lhs = std::move(lhs);
                lhs = std::move(e);
                continue;
            }
            if (cs_ && ((Is(T::Lt) && Is(T::Lt, 1) && Peek(1).loc.col == Peek().loc.col + 1) ||
                        (Is(T::Gt) && Is(T::Gt, 1) && Peek(1).loc.col == Peek().loc.col + 1)))
                throw ParseError{Peek().loc, std::string("C# feature '") + (Is(T::Lt) ? "<<" : ">>") + "' (bit shifts) isn't supported yet: multiply or divide by 2"};
            if (cs_ && IsWord("switch")) throw ParseError{Peek().loc, "C# feature 'switch expressions' isn't supported yet: use a switch statement or ?:"};
            if (cs_ && IsWord("with")) throw ParseError{Peek().loc, "C# feature 'with expressions' isn't supported yet"};
            int p = Prec(Peek().type);
            if (p < 0 || p <= minPrec - 1 || p < minPrec) break;
            if (++operators_ > kMaxOperators)
                throw ParseError{Peek().loc, "This expression is too long (more than " + std::to_string(kMaxOperators) + " operators): split it up"};
            auto e = Make(EK::Binary, Peek().loc);
            e->op = Peek().type; ++pos_;
            e->lhs = std::move(lhs);
            e->rhs = Binary(p + 1);
            lhs = std::move(e);
        }
        return lhs;
    }
    // The code of a char literal's one UTF-8 character.
    static std::int32_t DecodeChar(const std::string& s) {
        std::size_t i = 0;
        return s.empty() ? 0 : (std::int32_t)utf8::Next(s, i);
    }
    bool IsCastAhead() const {
        if (cs_ && Is(T::LParen) && Is(T::Ident, 1) && Is(T::Lt, 2)) {   // (List<int>)x, (Box<T>)x
            int depth = 0;
            std::size_t o = 2;
            for (; o < 64; ++o) {
                if (Is(T::Lt, o)) ++depth;
                else if (Is(T::Gt, o)) { if (--depth == 0) break; }
                else if (!(IsTypeStart(o) || Is(T::Comma, o))) return false;
            }
            if (!Is(T::RParen, o + 1)) return false;
            switch (Peek(o + 2).type) {
                case T::Ident: case T::LParen: case T::KwThis: case T::KwNew: return true;
                default: return false;
            }
        }
        if (!Is(T::LParen) || !Is(T::RParen, 2)) return false;
        switch (Peek(1).type) {
            case T::KwInt: case T::KwFloat: case T::KwBool: case T::KwString: return true;
            case T::Ident:
                // (Name)x is a cast when what follows can only start a value, as in C#.
                switch (Peek(3).type) {
                    case T::Ident: case T::IntLit: case T::FloatLit: case T::StringLit: case T::LParen: case T::Not:
                    case T::KwTrue: case T::KwFalse: case T::KwNull: case T::KwThis: case T::KwNew: return true;
                    default: return false;
                }
            default: return false;
        }
    }
    ExprPtr Unary() {
        SrcLoc l = Peek().loc;
        const bool prefixed = Is(T::Minus) || Is(T::Not) || Is(T::Plus) || Is(T::PlusPlus) || Is(T::MinusMinus) || IsCastAhead();
        if (!prefixed) return Postfix();
        NestGuard guard(nesting_, l);   // - - - ... x recurses here, not through Assignment
        if (Is(T::Minus) || Is(T::Not)) {
            auto e = Make(EK::Unary, l); e->op = Peek().type; ++pos_;
            e->lhs = Unary();
            return e;
        }
        if (Is(T::Plus)) { ++pos_; return Unary(); }
        if (Is(T::PlusPlus) || Is(T::MinusMinus)) {
            auto e = Make(EK::IncDec, l); e->op = Peek().type; e->prefix = true; ++pos_;
            e->lhs = Unary();
            return e;
        }
        if (IsCastAhead()) {
            auto e = Make(EK::Cast, l); ++pos_;
            e->typeArg = Type(false);
            Expect(T::RParen, "')'");
            e->lhs = Unary();
            return e;
        }
        return Postfix();
    }
    std::vector<ExprPtr> Args() {
        std::vector<ExprPtr> a;
        Expect(T::LParen, "'('");
        if (!Is(T::RParen)) do { a.push_back(Argument()); } while (Match(T::Comma));
        Expect(T::RParen, "')'");
        return a;
    }
    // One argument of a call. C# (ECMA-334 12.6.2): name: value, out x, out var x / out int x (declares x), ref x.
    ExprPtr Argument() {
        if (!cs_) return Expression();
        std::string named;
        SrcLoc namedAt{};
        if (Is(T::Ident) && Is(T::Colon, 1)) { named = Peek().text; namedAt = Peek().loc; pos_ += 2; }
        const bool out = IsWord("out") && !Is(T::Comma, 1) && !Is(T::RParen, 1) && !Is(T::Dot, 1);
        const bool ref = IsWord("ref") && !Is(T::Comma, 1) && !Is(T::RParen, 1) && !Is(T::Dot, 1);
        if (IsWord("in") && !Is(T::Comma, 1) && !Is(T::RParen, 1) && !Is(T::Dot, 1))
            throw ParseError{Peek().loc, "C# feature 'in' arguments isn't supported yet: pass the value itself"};
        ExprPtr e;
        if (!out && !ref) e = Expression();
        else {
            ++pos_;
            bool decl = false;
            if (out) {
                switch (Peek().type) {
                    case T::KwVar: case T::KwInt: case T::KwFloat: case T::KwBool: case T::KwString: decl = Is(T::Ident, 1); break;
                    case T::Ident: { const std::size_t end = TypeEndAhead(); decl = end > 0 && Is(T::Ident, end); break; }
                    default: break;
                }
            }
            if (decl) {
                TypeRef t = Type(true);
                e = Make(EK::Name, Peek().loc);
                e->name = Expect(T::Ident, "a variable name").text;
                e->typeArg = std::move(t);
                e->outDecl = true;
            } else {
                e = Unary();
            }
            e->isOut = out;
            e->isRef = ref;
        }
        e->argName = named;
        if (!named.empty()) e->argNameLoc = namedAt;
        return e;
    }
    // <int, List<string>>( after a name: a generic call's type arguments (not a < b > (c)).
    bool IsGenericCallAhead() const {
        if (!Is(T::Lt)) return false;
        if (!cs_) return Is(T::Ident, 1) && Is(T::Gt, 2) && Is(T::LParen, 3);
        int depth = 0;
        for (std::size_t o = 0; o < 64; ++o) {
            const T t = Peek(o).type;
            if (t == T::Lt) ++depth;
            else if (t == T::Gt) { if (--depth == 0) return Is(T::LParen, o + 1); }
            else if (!(IsTypeStart(o) || t == T::Comma || t == T::Dot || t == T::LBracket || t == T::RBracket)) return false;
        }
        return false;
    }
    // Reads <A, B> after a generic call's name into e.typeArg / e.typeArgs.
    void GenericArgs(Expr& e) {
        Expect(T::Lt, "'<'");
        do { e.typeArgs.push_back(Type(false)); } while (Match(T::Comma));
        Expect(T::Gt, "'>'");
        e.typeArg = e.typeArgs[0];
    }
    ExprPtr Postfix() {
        ExprPtr e = Primary();
        // With ?. in the chain, the whole chain gives null when a ?. finds null.
        SrcLoc condLoc;
        std::string condName;
        bool cond = false;
        for (;;) {
            if (Is(T::Dot) || Is(T::QuestionDot)) {
                const bool q = Is(T::QuestionDot);
                if (q && !cond) {
                    cond = true; condLoc = Peek().loc;
                    condName = e->kind == EK::Name || e->kind == EK::Member || e->kind == EK::Call ? e->name : "this value";
                }
                ++pos_;
                SrcLoc l = Peek().loc;
                std::string name = Expect(T::Ident, "a member name after '.'").text;
                if (IsGenericCallAhead() || Is(T::LParen)) {
                    auto c = Make(EK::Call, l);
                    c->name = name; c->object = std::move(e);
                    if (IsGenericCallAhead()) GenericArgs(*c);
                    c->args = Args();
                    c->nullCond = q;
                    e = std::move(c);
                } else {
                    auto m = Make(EK::Member, l);
                    m->name = name; m->object = std::move(e);
                    m->nullCond = q;
                    e = std::move(m);
                }
                continue;
            }
            if (Is(T::LParen) && e->kind == EK::Name) {
                auto c = Make(EK::Call, e->loc);
                c->name = e->name;
                c->args = Args();
                e = std::move(c);
                continue;
            }
            if (Is(T::LParen) && (e->kind == EK::Call || e->kind == EK::Index)) {   // calling the function a call or an item gives
                auto c = Make(EK::Call, Peek().loc);
                c->name = "Invoke";
                c->object = std::move(e);
                c->args = Args();
                c->bind = Bind::Invoke;   // marks the implicit Invoke for the checker
                e = std::move(c);
                continue;
            }
            if (Is(T::LBracket)) {
                auto ix = Make(EK::Index, Peek().loc);
                ++pos_;
                ix->lhs = Expression();
                if (Is(T::Comma)) throw ParseError{Peek().loc, "Multi-dimensional arrays aren't supported: use a[i][j]"};
                Expect(T::RBracket, "']'");
                ix->object = std::move(e);
                e = std::move(ix);
                continue;
            }
            if (Is(T::PlusPlus) || Is(T::MinusMinus)) {
                if (cond) throw ParseError{Peek().loc, "Something reached with ?. can't be changed: check for null first"};
                auto i = Make(EK::IncDec, Peek().loc); i->op = Peek().type; ++pos_;
                i->lhs = std::move(e);
                e = std::move(i);
                continue;
            }
            break;
        }
        if (cond) {
            auto w = Make(EK::NullCond, condLoc);
            w->name = condName;
            w->lhs = std::move(e);
            return w;
        }
        return e;
    }
    ExprPtr Primary() {
        const Token& t = Peek();
        SrcLoc l = t.loc;
        switch (t.type) {
            case T::IntLit: {
                ++pos_;
                auto e = Make(EK::IntLit, l);
                try {
                    long long v = std::stoll(t.text);
                    if (v > 2147483647LL) throw ParseError{l, t.text + " is too big for an int"};
                    e->ival = (std::int32_t)v;
                } catch (const std::out_of_range&) { throw ParseError{l, t.text + " is too big for an int"}; }
                return e;
            }
            case T::FloatLit: {
                ++pos_;
                auto e = Make(EK::FloatLit, l);
                try { e->fval = std::stof(t.text); }   // throws when the value doesn't fit a float
                catch (const std::exception&) { throw ParseError{l, "number out of range"}; }
                return e;
            }
            case T::StringLit: { ++pos_; auto e = Make(EK::StringLit, l); e->sval = t.text; return e; }
            case T::InterpBegin: {
                ++pos_;
                auto e = Make(EK::Interp, l);
                while (!Is(T::InterpEnd) && !Is(T::End)) {
                    if (Is(T::StringLit)) {
                        auto part = Make(EK::StringLit, Peek().loc);
                        part->sval = Peek().text;
                        ++pos_;
                        e->args.push_back(std::move(part));
                        continue;
                    }
                    Expect(T::InterpHole, "'{'");
                    ExprPtr v = Expression();
                    if (Is(T::InterpFormat)) {
                        auto f = Make(EK::Format, Peek().loc);
                        f->sval = Peek().text;
                        ++pos_;
                        f->lhs = std::move(v);
                        v = std::move(f);
                    }
                    Expect(T::InterpHoleEnd, "'}' to close the { }");
                    e->args.push_back(std::move(v));
                }
                Expect(T::InterpEnd, "the end of the text");
                return e;
            }
            case T::KwTrue: case T::KwFalse: { ++pos_; auto e = Make(EK::BoolLit, l); e->bval = t.type == T::KwTrue; return e; }
            case T::KwNull: { ++pos_; return Make(EK::NullLit, l); }
            case T::KwThis: { ++pos_; return Make(EK::This, l); }
            case T::KwNew: {
                ++pos_;
                auto e = Make(EK::New, l);
                if (Is(T::LBracket) && Is(T::RBracket, 1)) {   // new[] { ... }: the items give the type
                    pos_ += 2;
                    e->kind = EK::NewArray;
                    e->hasInit = true;
                    e->args = ArrayItems();
                    return e;
                }
                if (cs_ && Is(T::LParen)) throw ParseError{Peek().loc, "C# feature 'new()' without a type isn't supported yet: write new TypeName(...)"};
                e->typeArg = Type(false);
                if (Is(T::LBracket)) {   // new T[n], new T[n][]
                    e->kind = EK::NewArray;
                    ++pos_;
                    e->lhs = Expression();
                    if (Is(T::Comma)) throw ParseError{Peek().loc, "Multi-dimensional arrays aren't supported: use an array of arrays, new int[n][]"};
                    Expect(T::RBracket, "']'");
                    ++e->typeArg.rank;
                    while (Is(T::LBracket) && Is(T::RBracket, 1)) {
                        pos_ += 2;
                        if (++e->typeArg.rank > 32) throw ParseError{l, "Too many [] in this type"};
                    }
                    if (Is(T::LBracket)) throw ParseError{Peek().loc, "Only the first [ ] of new can have a length: new int[3][]"};
                } else if (e->typeArg.rank > 0) {
                    e->kind = EK::NewArray;
                    if (!Is(T::LBrace)) throw ParseError{Peek().loc, "An array needs a length or its items: new int[3] or new int[] { 1, 2, 3 }"};
                }
                if (e->kind == EK::NewArray) {
                    if (Is(T::LBrace)) { e->hasInit = true; e->args = ArrayItems(); }
                    return e;
                }
                const bool parens = Is(T::LParen);
                if (parens) e->args = Args();
                if (Is(T::LBrace)) {   // new List<int> { 1, 2 }
                    if (!e->args.empty()) throw ParseError{Peek().loc, "Give either the values in ( ) or the items in { }, not both"};
                    e->hasInit = true;
                    e->args = ArrayItems();
                } else if (!parens) {
                    throw ParseError{Peek().loc, "Expected ( ) or { ... } after new " + e->typeArg.name};
                }
                return e;
            }
            case T::LParen: {
                ++pos_;
                ExprPtr e = Expression();
                Expect(T::RParen, "')'");
                return e;
            }
            case T::Ident: {
                if (cs_ && t.text == "throw") throw ParseError{l, "C# feature 'throw' inside an expression isn't supported yet: use an if, then a throw statement"};
                if (cs_ && (t.text == "typeof" || t.text == "default") && Is(T::LParen, 1)) {   // typeof(T), default(T)
                    pos_ += 2;
                    auto c = Make(EK::Call, l);
                    c->name = t.text;
                    c->typeArg = Type(false);
                    Expect(T::RParen, "')'");
                    return c;
                }
                if (cs_ && t.text == "default" && !Is(T::Colon, 1)) {   // the default literal: its type comes from where it goes
                    ++pos_;
                    auto c = Make(EK::Call, l);
                    c->name = "default";
                    return c;
                }
                ++pos_;
                if (IsGenericCallAhead()) {
                    auto c = Make(EK::Call, l);
                    c->name = t.text;
                    GenericArgs(*c);
                    c->args = Args();
                    return c;
                }
                auto e = Make(EK::Name, l);
                e->name = t.text;
                return e;
            }
            case T::KwInt: case T::KwFloat: case T::KwBool: case T::KwString: {
                if (cs_ && Is(T::Dot, 1)) {   // C#: int.Parse, string.Join, float.MaxValue: the type's static members
                    ++pos_;
                    auto e = Make(EK::Name, l);
                    e->name = t.text;
                    return e;
                }
                throw ParseError{l, "'" + t.text + "' can't be used as a value here"};
            }
            case T::CharLit: {
                ++pos_;
                auto e = Make(EK::CharLit, l);
                e->ival = DecodeChar(t.text);
                return e;
            }
            default:
                throw ParseError{l, std::string("Expected a value here, not ") + (t.text.empty() ? TokenName(t.type) : "'" + t.text + "'")};
        }
    }
};

} // namespace

void Parse(const std::vector<Token>& toks, Program& out) {
    Parser p(toks, out);
    p.File();
}

// ---- Tokens: the shared OkayScript lexer ----------------------------------------------------------------------------
// Since 2026-12-05 this front end has no lexer of its own (engine/src/Script/Lexer.cpp was deleted): it reads with
// okayscript::Lexer in its engine dialect (okayscript/include/okayscript/Lexer.hpp, LexOptions::engine) and only turns
// the shared token kinds into this parser's T, with this language's keywords.

const char* TokenName(T t) {
    switch (t) {
        case T::End: return "end of file"; case T::Ident: return "a name"; case T::IntLit: return "a number";
        case T::FloatLit: return "a number"; case T::StringLit: return "text";
        case T::LParen: return "'('"; case T::RParen: return "')'"; case T::LBrace: return "'{'";
        case T::RBrace: return "'}'"; case T::LBracket: return "'['"; case T::RBracket: return "']'";
        case T::Comma: return "','"; case T::Dot: return "'.'"; case T::Semicolon: return "';'";
        case T::Colon: return "':'"; case T::Question: return "'?'";
        case T::Plus: return "'+'"; case T::Minus: return "'-'"; case T::Star: return "'*'"; case T::Slash: return "'/'";
        case T::Percent: return "'%'"; case T::Not: return "'!'"; case T::Lt: return "'<'"; case T::Gt: return "'>'";
        case T::Le: return "'<='"; case T::Ge: return "'>='"; case T::EqEq: return "'=='"; case T::NotEq: return "'!='";
        case T::AndAnd: return "'&&'"; case T::OrOr: return "'||'"; case T::Assign: return "'='";
        case T::PlusEq: return "'+='"; case T::MinusEq: return "'-='"; case T::StarEq: return "'*='";
        case T::SlashEq: return "'/='"; case T::PercentEq: return "'%='"; case T::PlusPlus: return "'++'";
        case T::MinusMinus: return "'--'";
        case T::QuestionDot: return "'?.'"; case T::QuestionQuestion: return "'??'"; case T::QuestionQuestionEq: return "'?\?='";
        case T::Arrow: return "'=>'";
        case T::InterpBegin: return "$\"";
        case T::InterpHole: return "'{'";
        case T::InterpHoleEnd: return "'}'";
        case T::InterpEnd: return "the end of the $\"...\" text";
        case T::InterpFormat: return "a format";
        case T::CharLit: return "a char";
        default: return "a keyword";
    }
}

namespace {
const std::unordered_map<std::string, T>& Keywords() {
    static const std::unordered_map<std::string, T> k = {
        {"class", T::KwClass}, {"public", T::KwPublic}, {"private", T::KwPrivate}, {"void", T::KwVoid},
        {"int", T::KwInt}, {"float", T::KwFloat}, {"bool", T::KwBool}, {"string", T::KwString},
        {"var", T::KwVar}, {"if", T::KwIf}, {"else", T::KwElse}, {"while", T::KwWhile}, {"for", T::KwFor},
        {"return", T::KwReturn}, {"break", T::KwBreak}, {"continue", T::KwContinue}, {"true", T::KwTrue},
        {"false", T::KwFalse}, {"null", T::KwNull}, {"new", T::KwNew}, {"this", T::KwThis},
        {"const", T::KwConst}};
    return k;
}

T KindOf(const okayscript::Token& t) {
    using K = okayscript::Tok;
    switch (t.type) {
        case K::Ident: { auto k = Keywords().find(t.text); return k != Keywords().end() ? k->second : T::Ident; }
        case K::Number: return t.isFloat ? T::FloatLit : T::IntLit;
        case K::String: return T::StringLit;
        case K::Char: return T::CharLit;
        case K::InterpBegin: return T::InterpBegin;
        case K::InterpHole: return T::InterpHole;
        case K::InterpFormat: return T::InterpFormat;
        case K::InterpHoleEnd: return T::InterpHoleEnd;
        case K::InterpEnd: return T::InterpEnd;
        case K::LParen: return T::LParen; case K::RParen: return T::RParen;
        case K::LBrace: return T::LBrace; case K::RBrace: return T::RBrace;
        case K::LBracket: return T::LBracket; case K::RBracket: return T::RBracket;
        case K::Comma: return T::Comma; case K::Dot: return T::Dot; case K::Semicolon: return T::Semicolon;
        case K::Colon: return T::Colon; case K::Question: return T::Question;
        case K::Plus: return T::Plus; case K::Minus: return T::Minus; case K::Star: return T::Star;
        case K::Slash: return T::Slash; case K::Percent: return T::Percent; case K::Not: return T::Not;
        case K::Lt: return T::Lt; case K::Gt: return T::Gt; case K::Le: return T::Le; case K::Ge: return T::Ge;
        case K::Eq: return T::EqEq; case K::Ne: return T::NotEq; case K::And: return T::AndAnd; case K::Or: return T::OrOr;
        case K::Assign: return T::Assign; case K::PlusEq: return T::PlusEq; case K::MinusEq: return T::MinusEq;
        case K::StarEq: return T::StarEq; case K::SlashEq: return T::SlashEq; case K::PercentEq: return T::PercentEq;
        case K::Inc: return T::PlusPlus; case K::Dec: return T::MinusMinus;
        case K::QuestionDot: return T::QuestionDot; case K::QuestionQuestion: return T::QuestionQuestion;
        case K::QuestionQuestionEq: return T::QuestionQuestionEq; case K::Arrow: return T::Arrow;
        default: return T::End;   // the engine dialect makes no other kind
    }
}
} // namespace

std::vector<Token> Lex(const std::string& src, std::vector<ScriptDiagnostic>& diags, bool csharp) {
    okayscript::LexOptions opt;
    opt.engine = true;
    opt.csharp = csharp;
    okayscript::Lexer lexer(src, opt);
    std::vector<okayscript::Token> shared = lexer.Scan();
    std::vector<Token> out;
    out.reserve(shared.size());
    for (okayscript::Token& s : shared) {
        Token t;
        t.type = KindOf(s);
        t.text = std::move(s.text);
        t.loc = {s.line, s.column};
        out.push_back(std::move(t));
    }
    for (const okayscript::LexProblem& e : lexer.Problems()) diags.push_back({e.line, e.message, 0, e.column});
    return out;
}

} // namespace okay::script
