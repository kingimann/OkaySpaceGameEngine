// The OkayScript parser (recursive descent, one function per precedence level). Moved from the engine's
// OkayScriptVM.cpp (written for this project); changes: statement and call lines for runtime errors, lines inside
// interpolated strings, declaration words stop at the end of their line, top-level statement words are not functions.
#include "okayscript/Parser.hpp"
#include "okayscript/Bytecode.hpp"
#include "okayscript/Environment.hpp"
#include "okayscript/Error.hpp"
#include "okayscript/Lexer.hpp"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

namespace okayscript {

namespace {
std::atomic<int> g_nextLambda{1};   // lambda ids are unique across every program in the process
} // namespace

int NextLambdaId(int count) { return g_nextLambda.fetch_add(count); }

class ParserImpl {
    friend class Parser;
public:
    explicit ParserImpl(std::vector<Token> toks) : m_toks(std::move(toks)) {
        if (m_toks.empty() || m_toks.back().type != Tok::End) m_toks.push_back(Token{Tok::End, "", 0, 0});
        for (int i = 0; i < 4; ++i) m_toks.push_back(m_toks.back());   // look-ahead padding past End
        try {
            ExpandTypeAliases();
        } catch (const ScriptError& e) {   // thrown where the program is parsed, as any other mistake
            m_aliasError = std::make_unique<ScriptError>(e);
        }
        ScanEnums(); ScanUserClasses();
    }

    // ---- type aliases (design note 150; LANGUAGE_COMPLETENESS T-55): `type Name = Existing` and `type Many<T> =
    // List<T>` at the top level, as in the native compiler (design note 116.3). An alias is another name for a type,
    // not a new one, so the script runner swaps each use of the name for the tokens of the type it names (with the
    // type arguments put in for the parameters) before anything else reads the file; the declaration itself goes.
    // The native compiler's refusals: in a function or a type (OS2261), a language type's name (OS2261), a name
    // declared twice (OS2004), an alias that names itself through other aliases (OS2261, at the name that closes the
    // circle), the wrong number of type arguments (OS2056).
    struct TypeAlias {
        std::vector<std::string> params;
        std::vector<Token> target;
        std::size_t declTok = 0;   // the name's token, for messages
        int state = 0;             // 0 not expanded yet, 1 being expanded, 2 expanded
    };
    static bool IsLanguageTypeName(const std::string& w) {
        static const std::set<std::string> k = {"int", "long", "short", "signed", "unsigned", "float", "double", "char",
                                                "bool", "string", "string_view", "void", "var", "ptr", "dynamic"};
        return k.count(w) != 0;
    }
    void ExpandTypeAliases() {
        std::unordered_map<std::string, TypeAlias> aliases;
        std::vector<std::string> order;
        std::vector<Token> kept;
        kept.reserve(m_toks.size());
        std::map<std::string, int> typeNames;   // struct, class, enum and interface names of the file, and their lines
        for (std::size_t i = 0; i + 1 < m_toks.size(); ++i)
            if (m_toks[i].type == Tok::Ident && m_toks[i + 1].type == Tok::Ident &&
                (m_toks[i].text == "struct" || m_toks[i].text == "class" || m_toks[i].text == "enum" ||
                 m_toks[i].text == "interface"))
                typeNames.emplace(m_toks[i + 1].text, m_toks[i].line);
        int depth = 0;
        for (std::size_t i = 0; i < m_toks.size(); ++i) {
            const Token& t = m_toks[i];
            if (t.type == Tok::LBrace) ++depth;
            if (t.type == Tok::RBrace) --depth;
            const bool lineStart = i == 0 || m_toks[i - 1].line != t.line ||
                                   (m_toks[i - 1].type == Tok::Ident && m_toks[i - 1].text == "public" &&
                                    (i < 2 || m_toks[i - 2].line != t.line));
            // `type Name = T` / `type Name<A, B> = T`: the target starts with a name or '(' (a function type), so a
            // variable of a type called `type` (`type x = 5`, an old script) is not read as one
            if (!(t.type == Tok::Ident && t.text == "type" && lineStart && m_toks[i + 1].type == Tok::Ident &&
                  m_toks[i + 1].line == t.line && (m_toks[i + 2].type == Tok::Assign || m_toks[i + 2].type == Tok::Lt))) {
                kept.push_back(t);
                continue;
            }
            std::size_t j = i + 2;
            TypeAlias a;
            a.declTok = i + 1;
            const std::string& name = m_toks[i + 1].text;
            if (m_toks[j].type == Tok::Lt) {
                for (++j; m_toks[j].type == Tok::Ident; j += 2) {
                    a.params.push_back(m_toks[j].text);
                    if (m_toks[j + 1].type != Tok::Comma) { ++j; break; }
                }
                if (m_toks[j].type != Tok::Gt || a.params.empty()) { kept.push_back(t); continue; }
                ++j;
            }
            if (m_toks[j].type != Tok::Assign) { kept.push_back(t); continue; }
            const Token& first = m_toks[j + 1];
            if (first.line != t.line || (first.type != Tok::Ident && first.type != Tok::LParen)) { kept.push_back(t); continue; }
            const Token& nameTok = m_toks[i + 1];
            if (depth > 0)
                throw ScriptError("error OS2261: a type alias is declared in the module, outside functions", t.line, t.column);
            if (IsLanguageTypeName(name))
                throw ScriptError("error OS2261: `" + name + "` is a type of the language: give the alias another name",
                                  nameTok.line, nameTok.column);
            if (aliases.count(name) || typeNames.count(name)) {
                const int at = aliases.count(name) ? m_toks[aliases[name].declTok].line : typeNames[name];
                throw ScriptError("error OS2004: `" + name + "` is already defined (line " + std::to_string(at) + ")",
                                  nameTok.line, nameTok.column);
            }
            for (j = j + 1; m_toks[j].type != Tok::End && m_toks[j].line == t.line && m_toks[j].type != Tok::Semicolon; ++j)
                a.target.push_back(m_toks[j]);
            if (m_toks[j].type == Tok::Semicolon && m_toks[j].line == t.line) ++j;
            if (kept.size() && kept.back().type == Tok::Ident && kept.back().text == "public" && kept.back().line == t.line)
                kept.pop_back();
            order.push_back(name);
            aliases.emplace(name, std::move(a));
            i = j - 1;
        }
        if (aliases.empty()) return;
        // each alias's target with the aliases inside it put in, in the order written (a circle is found where it closes)
        std::vector<std::string> stack;
        std::function<void(const std::string&)> expand = [&](const std::string& name) {
            TypeAlias& a = aliases[name];
            if (a.state == 2) return;
            a.state = 1;
            stack.push_back(name);
            a.target = SwapAliases(a.target, aliases, a.params, [&](const std::string& inner, const Token& at) {
                TypeAlias& b = aliases[inner];
                if (b.state == 1) {
                    std::string path;
                    auto from = std::find(stack.begin(), stack.end(), inner);
                    for (auto k = from; k != stack.end(); ++k) path += *k + " -> ";
                    throw ScriptError("error OS2261: the type alias `" + inner + "` names itself (" + path + inner +
                                      "): an alias is another name for a type that exists without it", at.line, at.column);
                }
                expand(inner);
            });
            stack.pop_back();
            a.state = 2;
        };
        for (const std::string& n : order) expand(n);
        m_toks = SwapAliases(kept, aliases, {}, [](const std::string&, const Token&) {});
    }
    // `toks` with every use of an alias swapped for its target (generic ones with their arguments). `before(name, at)`
    // is called first for each alias met (ExpandTypeAliases expands it there). `params`: names that stay as they are
    // (the type parameters of the alias whose target this is).
    template <class Before>
    std::vector<Token> SwapAliases(const std::vector<Token>& toks, std::unordered_map<std::string, TypeAlias>& aliases,
                                   const std::vector<std::string>& params, Before before) {
        std::vector<Token> out;
        for (std::size_t i = 0; i < toks.size(); ++i) {
            const Token& t = toks[i];
            const bool afterDot = i > 0 && toks[i - 1].type == Tok::Dot;   // a field or a member: `p.Id`
            // the lexer reads `Shade.Green` as one name: the alias is the part before the first '.'
            const std::size_t dot = t.type == Tok::Ident ? t.text.find('.') : std::string::npos;
            const std::string head = t.type == Tok::Ident ? t.text.substr(0, dot) : std::string();
            auto it = t.type == Tok::Ident && !afterDot && std::find(params.begin(), params.end(), head) == params.end()
                          ? aliases.find(head) : aliases.end();
            if (it == aliases.end()) {
                out.push_back(t);
                continue;
            }
            if (dot != std::string::npos) {   // `Shade.Green`: an alias of one name only (an enum's or a struct's)
                before(head, t);
                const TypeAlias& a = it->second;
                Token y = t;
                if (a.params.empty() && a.target.size() == 1 && a.target[0].type == Tok::Ident)
                    y.text = a.target[0].text + t.text.substr(dot);
                out.push_back(y);
                continue;
            }
            before(t.text, t);
            const TypeAlias& a = it->second;
            std::vector<std::vector<Token>> args;
            std::size_t end = i + 1;
            if (!a.params.empty()) {
                auto wrongCount = [&](std::size_t got) {
                    std::string decl = t.text + "<";
                    for (std::size_t k = 0; k < a.params.size(); ++k) decl += (k ? ", " : "") + a.params[k];
                    return ScriptError("error OS2056: `" + t.text + "` takes " + std::to_string(a.params.size()) +
                                       " type argument" + (a.params.size() == 1 ? "" : "s") + " (" + decl + ">), got " +
                                       std::to_string(got), t.line, t.column);
                };
                if (i + 1 >= toks.size() || toks[i + 1].type != Tok::Lt) throw wrongCount(0);
                int d = 0;
                args.emplace_back();
                for (end = i + 1; end < toks.size(); ++end) {
                    const Tok k = toks[end].type;
                    if (k == Tok::Lt && d++ == 0) continue;
                    if (k == Tok::Gt && --d == 0) { ++end; break; }
                    if (k == Tok::Comma && d == 1) { args.emplace_back(); continue; }
                    if (k == Tok::End) break;
                    args.back().push_back(toks[end]);
                }
                for (auto& arg : args) arg = SwapAliases(arg, aliases, params, before);   // `ById<Id>`
                if (args.size() != a.params.size()) throw wrongCount(args.size());
            } else if (i + 3 < toks.size() && toks[i + 1].type == Tok::Lt && toks[i + 2].type == Tok::Ident &&
                       (toks[i + 3].type == Tok::Gt || toks[i + 3].type == Tok::Comma)) {
                // `Id<int> x`: only a generic alias takes type arguments (an alias is a type, never a value to compare)
                throw ScriptError("error OS2056: `" + t.text + "` takes no type arguments", t.line, t.column);
            }
            for (const Token& x : a.target) {
                auto p = x.type == Tok::Ident ? std::find(a.params.begin(), a.params.end(), x.text) : a.params.end();
                if (p != a.params.end()) {
                    for (const Token& y : args[static_cast<std::size_t>(p - a.params.begin())]) out.push_back(y);
                    continue;
                }
                Token y = x;   // the type's tokens stand where the alias's name was written
                y.line = t.line;
                y.column = t.column;
                out.push_back(y);
            }
            i = end - 1;
        }
        return out;
    }
    bool AtEnd() const { return Check(Tok::End); }

    // C# enums anywhere in the file: `enum State { Idle, Run = 5, Jump }` makes
    // State.Idle / State.Run / State.Jump number constants (0, 5, 6).
    void ScanEnums() {
        for (std::size_t i = 0; i + 2 < m_toks.size(); ++i) {
            if (m_toks[i].type != Tok::Ident || m_toks[i].text != "enum" || m_toks[i + 1].type != Tok::Ident) continue;
            const std::string en = m_toks[i + 1].text;
            std::size_t j = i + 2;
            while (m_toks[j].type != Tok::LBrace && m_toks[j].type != Tok::End) ++j;   // `: byte`
            if (m_toks[j].type != Tok::LBrace) continue;
            m_enums.insert(en);
            double next = 0;
            for (++j; m_toks[j].type != Tok::RBrace && m_toks[j].type != Tok::End; ++j) {
                if (m_toks[j].type != Tok::Ident) continue;
                std::string member = m_toks[j].text;
                if (m_toks[j + 1].type == Tok::Assign) {
                    bool neg = m_toks[j + 2].type == Tok::Minus;
                    const Token& v = m_toks[j + 2 + (neg ? 1 : 0)];
                    if (v.type == Tok::Number) next = neg ? -v.number : v.number;
                    else if (auto it = m_enumValues.find(en + "." + v.text); it != m_enumValues.end()) next = it->second;
                }
                m_enumValues[en + "." + member] = next;
                next += 1;
                while (m_toks[j + 1].type != Tok::Comma && m_toks[j + 1].type != Tok::RBrace && m_toks[j + 1].type != Tok::End) ++j;
            }
        }
    }
    // Plain classes (`class Item { ... }`, no base) are real types made with `new`.
    // A class with a base (`class Hero : Behaviour`) is the component and is not recorded.
    // A class whose base is a plain class (`class Dog : Animal`) is a plain class too: it extends that one.
    void ScanUserClasses() {
        std::vector<std::pair<std::string, std::string>> withBase;   // (class, base)
        for (std::size_t i = 0; i + 1 < m_toks.size(); ++i) {
            if (m_toks[i].type != Tok::Ident) continue;
            if (m_toks[i].text != "class" && m_toks[i].text != "struct") continue;
            if (m_toks[i + 1].type != Tok::Ident) continue;
            const std::size_t j = SkipTypeSuffix(i + 2);
            if (m_toks[j].type == Tok::LBrace) m_userClasses.insert(m_toks[i + 1].text);
            else if (m_toks[j].type == Tok::Colon && m_toks[j + 1].type == Tok::Ident && m_toks[SkipTypeSuffix(j + 2)].type == Tok::LBrace)
                withBase.push_back({m_toks[i + 1].text, m_toks[j + 1].text});
        }
        for (bool grew = true; grew;) {
            grew = false;
            for (auto& cb : withBase)
                if (!m_userClasses.count(cb.first) && m_userClasses.count(cb.second)) { m_userClasses.insert(cb.first); grew = true; }
        }
    }
    // The base of the class declared at m_pos is a plain class: it is a plain class that extends it.
    bool BaseIsUserClass() const {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && m_toks[i].text != "class" && m_toks[i].text != "struct") ++i;
        if (m_toks[i].type != Tok::Ident || m_toks[i + 1].type != Tok::Ident) return false;
        i = SkipTypeSuffix(i + 2);
        return m_toks[i].type == Tok::Colon && m_toks[i + 1].type == Tok::Ident && m_userClasses.count(m_toks[i + 1].text);
    }
    // Skip `[modifiers] enum Name [: type] { ... }` (already collected by ScanEnums).
    bool SkipEnumDecl() {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && m_toks[i].text != "enum") ++i;
        if (m_toks[i].type != Tok::Ident || m_toks[i].text != "enum") return false;
        while (m_toks[i].type != Tok::LBrace && m_toks[i].type != Tok::End) ++i;
        int depth = 0;
        for (; m_toks[i].type != Tok::End; ++i) {
            if (m_toks[i].type == Tok::LBrace) ++depth;
            else if (m_toks[i].type == Tok::RBrace && --depth == 0) { ++i; break; }
        }
        m_pos = i;
        Match(Tok::Semicolon);
        return true;
    }

    // A module file (first line `module name`) is the native compiler's kind of file, with other rules (64-bit whole
    // numbers, static types): run as a script it would give wrong answers without a word, so it is refused at the
    // `module` line (the native compiler's own test, IsModuleSource: the first two tokens, on one line).
    void RefuseModuleFile() const {
        const Token& t = m_toks[0];
        if (t.type == Tok::Ident && t.text == "module" && m_toks[1].type == Tok::Ident && m_toks[1].line == t.line)
            throw ScriptError("this is a module file (`module " + m_toks[1].text + "`): the script runner can't run it; "
                              "compile it with `okayscript run <file>` or `okayscript build <file>`", t.line, t.column);
    }

    std::vector<StmtPtr> ParseProgram(std::unordered_map<std::string, FunctionDecl>& funcs) {
        RefuseModuleFile();
        if (m_aliasError) throw *m_aliasError;
        std::vector<StmtPtr> top;
        while (!Check(Tok::End)) ParseMember(top, funcs);
        return top;
    }
    std::unordered_map<std::string, UserClass> TakeClasses() { return std::move(m_classes); }

    // Parse for diagnostics only: keep going after a parse error by recording it
    // and re-synchronizing to the next statement boundary, so the editor can list
    // EVERY syntax error at once instead of just the first. The parsed output is
    // discarded — this exists purely to collect Diagnostic entries.
    // Syntax OkayScript accepts (so pasted C# runs) but that has no effect. Each is
    // reported once per line as a warning, so the editor can say exactly what to
    // delete instead of letting it look meaningful.
    std::vector<Diagnostic> NoEffectWarnings() const {
        std::vector<Diagnostic> w;
        std::set<std::pair<int, std::string>> seen;
        auto add = [&](int line, int col, const std::string& key, const std::string& msg) {
            if (seen.insert({line, key}).second) w.push_back({line, msg, 1, col});
        };
        static const std::unordered_map<std::string, const char*> kMods = {
            {"virtual",   "`virtual` does nothing: scripts don't inherit from each other. Delete it."},
            {"override",  "`override` does nothing: Start, Update and the other events are found by name. Delete it."},
            {"abstract",  "`abstract` does nothing in a script. Delete it."},
            {"sealed",    "`sealed` does nothing in a script. Delete it."},
            // a component's field (the C#-style class wrapper): `protected` is not refused there, it does nothing; in a
            // class of the script it is OS2191 (MemberVisibility)
            {"protected", "`protected` does nothing: use `public` to show a field in the Inspector, or leave it off."},
            {"partial",   "`partial` does nothing in a script. Delete it."},
            {"extern",    "`extern` does nothing in a script. Delete it."},
            {"unsafe",    "`unsafe` does nothing in a script. Delete it."},
            {"private",   "`private` is already the default (only `public` fields show in the Inspector). You can delete it."},
        };
        static const std::set<std::string> kNeverCalled = {
            "OnGUI", "OnApplicationQuit", "OnApplicationPause", "OnApplicationFocus", "OnBecameVisible",
            "OnBecameInvisible", "OnValidate", "Reset", "OnDrawGizmos", "OnDrawGizmosSelected", "OnPreRender",
            "OnPostRender", "OnRenderObject", "OnWillRenderObject", "OnParticleCollision", "OnControllerColliderHit",
            "OnJointBreak", "OnAnimatorMove", "OnAnimatorIK", "OnTransformParentChanged", "OnTransformChildrenChanged"};
        for (std::size_t i = 0; m_toks[i].type != Tok::End; ++i) {
            const Token& t = m_toks[i];
            const Token& nx = m_toks[i + 1];
            if (t.type == Tok::Number && t.suffix) {
                add(t.line, t.column, "suffix", "`" + t.text + "f`: the letter after the number does nothing (every number is "
                                      "already a decimal). Write " + t.text + ".");
                continue;
            }
            if (t.type != Tok::Ident) continue;
            if (t.text == "using" && nx.type == Tok::Ident)
                add(t.line, t.column, "using", "`using` does nothing: everything is already available. Delete this line.");
            else if (t.text == "namespace" && nx.type == Tok::Ident)
                add(t.line, t.column, "namespace", "`namespace` does nothing. Delete it (and its braces); keep what's inside.");
            else if ((t.text == "class" || t.text == "struct") && nx.type == Tok::Ident) {
                const std::size_t after = SkipTypeSuffix(i + 2);
                if (m_toks[after].type == Tok::Colon)
                    add(t.line, t.column, "class", "The class wrapper and `: " + m_toks[after + 1].text + "` do nothing: the fields "
                                         "and methods in this file are the component. Delete the `class " + nx.text +
                                         "` line and its braces.");
                // A plain `class Name { }` is a real script class. Only `: Base`
                // is still the old component wrapper, warned about above.
            } else if (nx.type == Tok::Ident || nx.type == Tok::Function) {   // `override function on_start()`
                auto m = kMods.find(t.text);
                if (m != kMods.end()) add(t.line, t.column, t.text, m->second);
            }
            if (kNeverCalled.count(t.text) && nx.type == Tok::LParen && i > 0 &&
                (m_toks[i - 1].type == Tok::Ident || m_toks[i - 1].type == Tok::Function))
                add(t.line, t.column, "never", "`" + t.text + "()` is never called by the engine, so this code won't run.");
        }
        return w;
    }

    std::vector<Diagnostic> ParseProgramRecovering() {
        std::vector<Diagnostic> diags;
        try {
            RefuseModuleFile();
        } catch (const ScriptError& e) {
            return {Diagnostic{e.line, e.what(), 0, e.column}};   // nothing else in it is script syntax
        }
        if (m_aliasError) return {Diagnostic{m_aliasError->line, m_aliasError->what(), 0, m_aliasError->column}};
        std::vector<StmtPtr> top;
        std::unordered_map<std::string, FunctionDecl> funcs;
        while (!Check(Tok::End)) {
            std::size_t before = m_pos;
            try {
                ParseMember(top, funcs);
            } catch (const ScriptError& e) {
                diags.push_back({ e.line, e.what(), 0, e.column });
                if (diags.size() >= 100) break;          // stop runaway cascades
                Synchronize(before);
            }
            if (m_pos == before) ++m_pos;                // guarantee forward progress
        }
        for (auto& d : m_semantic) diags.push_back(d);
        for (auto& d : NoEffectWarnings()) diags.push_back(d);
        std::stable_sort(diags.begin(), diags.end(),
                         [](const Diagnostic& a, const Diagnostic& b) { return a.line < b.line; });
        return diags;
    }

    // Parse one top-level (or in-class) member: a function, a C#-style method,
    // a `[public] class Name : OkaySource { ... }` wrapper (its methods/fields
    // are hoisted out, so pasted C# scripts work), or a statement.
    void ParseMember(std::vector<StmtPtr>& top, std::unordered_map<std::string, FunctionDecl>& funcs) {
        StmtNestGuard guard(m_stmtNesting, *this);
        SkipAttributes();   // C# attributes: [SerializeField], [Header("..")], ...
        // C# `using X;` lines — nothing to import.
        if (Check(Tok::Ident) && Peek().text == "using" && m_toks[m_pos + 1].type == Tok::Ident) {
            m_pos += 2;
            while (Check(Tok::Ident) || Check(Tok::Assign) || Check(Tok::Dot)) ++m_pos;   // using X = Y.Z;
            Match(Tok::Semicolon);
            return;
        }
        if (IsEnumAhead()) { SkipEnumDecl(); return; }
        if (AtRepeat()) { top.push_back(ParseStatement()); return; }   // before `repeat until (..)` reads as a function
        {   // C# words OkayScript has no meaning for: say so plainly instead of a confusing parse error
            std::size_t i = m_pos;
            while (m_toks[i].type == Tok::Ident && (m_toks[i].text == "public" || m_toks[i].text == "private" ||
                                                    m_toks[i].text == "internal")) ++i;
            if (m_toks[i].type == Tok::Ident && m_toks[i + 1].type == Tok::Ident &&
                (m_toks[i].text == "interface" || m_toks[i].text == "delegate" || m_toks[i].text == "record"))
                throw ScriptError("'" + m_toks[i].text + "' isn't part of OkayScript: use a class (class " + m_toks[i + 1].text +
                                  " { ... }), and a lambda or a function value for a callback", m_toks[i].line, m_toks[i].column);
        }
        // `namespace Game.Player { ... }` (or the file-scoped `namespace Game;`): its members are ours.
        if (Check(Tok::Ident) && Peek().text == "namespace" && m_toks[m_pos + 1].type == Tok::Ident) {
            m_pos += 2;
            while (Check(Tok::Ident) || Check(Tok::Dot)) ++m_pos;
            if (Match(Tok::Semicolon)) return;
            Expect(Tok::LBrace, "'{'");
            while (!Check(Tok::RBrace) && !Check(Tok::End)) ParseMember(top, funcs);
            Expect(Tok::RBrace, "'}'");
            return;
        }
        if (IsClassAhead()) {
            if (!ClassHasBase() || BaseIsUserClass()) { ParseUserClass(); return; }
            while (Check(Tok::Ident) && Peek().text != "class" && Peek().text != "struct") ++m_pos;  // modifiers
            Expect(Tok::Ident, "'class'");                                // the 'class' keyword
            Expect(Tok::Ident, "class name");                            // its name
            m_pos = SkipTypeSuffix(m_pos);                               // generic class Foo<T>
            if (Match(Tok::Colon)) {
                do { Expect(Tok::Ident, "base type"); m_pos = SkipTypeSuffix(m_pos); } while (Match(Tok::Comma));
            }
            Expect(Tok::LBrace, "'{'");
            while (!Check(Tok::RBrace) && !Check(Tok::End)) ParseMember(top, funcs);
            Expect(Tok::RBrace, "'}'");
            return;
        }
        if (FunctionAhead()) {                          // `[modifiers] function Name(params) [-> type] { }`
            m_asyncNext = AsyncModifierAhead();         // `async function` (design note 73)
            SkipModifiers();
            const int fl = Peek().line; std::string name; FunctionDecl decl = ParseFunction(name);
            decl.name = name; decl.line = fl; funcs[name] = std::move(decl);
        } else if (IsTypedFunctionAhead() || IsBareFunctionAhead()) {
            RefuseOldFunction("");                      // `void Start() { }`, `int F(int a) { }`, `update(dt) { }`
        } else {
            top.push_back(ParseStatement());
        }
    }

    // A brace-less OkayScript function: `name(params) { ... }` — a single
    // identifier, then a parenthesised list, then a '{'. That last '{' is what
    // tells it apart from an ordinary call statement like `on_key_move(5)` (which
    // is followed by a newline/';'), so the `function` keyword is optional.
    bool IsBareFunctionAhead() const {
        std::size_t i = m_pos;
        if (m_toks[i].type != Tok::Ident) return false;
        // Control-flow words that are lexed as identifiers (not keyword tokens)
        // can be `word (...) { ... }`, which otherwise looks exactly like a bare
        // function definition — exclude them so e.g. `foreach (x in xs) {}` is
        // parsed as a statement, not a function named "foreach".
        // switch / try / catch / throw too (the engine parser read a top-level `switch (x) { }` as a function
        // named switch; fixed here, test_parser "top-level statement words").
        static const std::set<std::string> kStatementWords = {"foreach", "do", "switch", "try", "catch", "throw", "finally"};
        if (kStatementWords.count(m_toks[i].text)) return false;
        if (m_toks[i + 1].type != Tok::LParen) return false;
        int depth = 0;
        for (i += 1; m_toks[i].type != Tok::End; ++i) {
            if (m_toks[i].type == Tok::LParen) ++depth;
            else if (m_toks[i].type == Tok::RParen && --depth == 0) { ++i; break; }
        }
        return m_toks[i].type == Tok::LBrace;
    }

    // Skip C# attributes like [SerializeField] or [Header("Stats")] that may
    // precede a field/method. Balanced brackets, so [Range(0, 1)] works too.
    void SkipAttributes() {
        while (Check(Tok::LBracket) && !IsDestructureAssignAhead()) {   // `[a, b] = ...` is not an attribute
            int depth = 0;
            do {
                if (Check(Tok::LBracket)) ++depth;
                else if (Check(Tok::RBracket)) --depth;
                ++m_pos;
            } while (depth > 0 && !Check(Tok::End));
        }
    }

    bool IsEnumAhead() const {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident) { if (m_toks[i].text == "enum") return m_toks[i + 1].type == Tok::Ident; ++i; }
        return false;
    }
    // A run of identifiers containing "class" (e.g. `public class Foo`).
    bool IsClassAhead() const {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident) {
            if (m_toks[i].text == "class" || m_toks[i].text == "struct") return m_toks[i + 1].type == Tok::Ident;
            ++i;
        }
        return false;
    }
    // `class Item {` is a plain class. `class Hero : Behaviour {` is the component.
    bool ClassHasBase() const {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && m_toks[i].text != "class" && m_toks[i].text != "struct") ++i;
        if (m_toks[i].type != Tok::Ident) return false;
        ++i;
        if (m_toks[i].type != Tok::Ident) return false;
        i = SkipTypeSuffix(i + 1);
        return m_toks[i].type == Tok::Colon;
    }

private:
    const Token& Peek() const { return m_toks[m_pos]; }
    const Token& Prev() const { return m_toks[m_pos - 1]; }
    bool Check(Tok t) const { return Peek().type == t; }
    bool Match(Tok t) { if (Check(t)) { ++m_pos; return true; } return false; }
    // What stopped the parse, for messages: 'name' for an identifier, else the token kind ("end of file", "';'").
    std::string GotText() const { return Peek().type == Tok::Ident ? "'" + Peek().text + "'" : std::string(TokName(Peek().type)); }
    const Token& Expect(Tok t, const char* msg) {
        if (!Check(t)) throw ScriptError(std::string("parse error: expected ") + msg + ", got " + GotText(), Peek().line, Peek().column);
        return m_toks[m_pos++];
    }

    // Error-recovery: after a parse error at `errStart`, skip past the offending
    // token and advance to the next likely statement start (just after a ';', or
    // before a top-level keyword) so parsing can resume and find further errors.
    void Synchronize(std::size_t errStart) {
        if (m_pos <= errStart) m_pos = errStart + 1;
        while (!Check(Tok::End)) {
            if (m_toks[m_pos - 1].type == Tok::Semicolon) return;
            switch (Peek().type) {
                case Tok::Function: case Tok::Var: case Tok::If:
                case Tok::While:    case Tok::For: case Tok::Return:
                    return;
                default: ++m_pos;
            }
        }
    }

    // `function Name(params) [-> type] { body }` (2026-12-05: the one way to write a named function or method). The
    // parameters may have types (`int a`) or not; so may the result: with no `->` a script function returns whatever
    // its `return` gives (the VM is typed while it runs), with `-> int` the value is converted as a typed variable's.
    FunctionDecl ParseFunction(std::string& nameOut) {
        Expect(Tok::Function, "'function'");
        nameOut = Expect(Tok::Ident, "function name").text;
        return ParseParamsAndBody(true);
    }
    // Modifier words before `function`, `var` or a type: `public`, `static`, `private` ...
    static bool IsModifierWord(const std::string& w) {
        static const std::set<std::string> k = {"public", "private", "protected", "internal", "static", "override",
                                                "virtual", "abstract", "sealed", "async", "extern", "unsafe", "readonly", "new"};
        return k.count(w) != 0;
    }
    // `[modifiers] function Name(`
    bool FunctionAhead() const {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && IsModifierWord(m_toks[i].text)) ++i;
        return m_toks[i].type == Tok::Function && m_toks[i + 1].type == Tok::Ident;
    }
    void SkipModifiers() { while (Check(Tok::Ident) && IsModifierWord(Peek().text)) ++m_pos; }
    // `-> type` after a function's parameters: the result (its kind; KAny for a class, a list or an array type).
    unsigned char ParseResultType(const Token& arrow) {
        const Token& t = Peek();
        if (t.type != Tok::Ident || t.line != arrow.line)
            throw ScriptError("parse error: expected the result type after '->', got " + GotText(), t.line, t.column);
        if (t.text == "void")
            throw ScriptError("error OS2101: leave out `-> void`: write nothing after the parameters", t.line, t.column);
        std::string word;
        const int n = BuiltinTypeAt(m_pos, word);   // `unsigned int` is two words; an old type word is an error here
        if (!n) word = t.text;
        m_pos += n ? n : 1;
        const std::size_t after = SkipTypeSuffix(m_pos);
        const bool suffix = after != m_pos;          // List<int>, int[]: kept as they come
        m_pos = after;
        return suffix ? (unsigned char)KAny : (unsigned char)(TypeKind(word) & 0x0F);
    }
    // The source text of tokens [from, to), for messages: `unsigned int`, `List<int>`, `int[]`.
    std::string Spell(std::size_t from, std::size_t to) const {
        std::string out;
        for (std::size_t i = from; i < to; ++i) {
            const Token& t = m_toks[i];
            std::string w = t.type == Tok::Ident ? t.text : TokName(t.type);
            if (t.type != Tok::Ident && w.size() >= 2 && w.front() == '\'') w = w.substr(1, w.size() - 2);
            if (t.type == Tok::Ident && i > from && m_toks[i - 1].type == Tok::Ident) out += " ";
            out += w;
            if (t.type == Tok::Comma) out += " ";
        }
        return out;
    }
    // A function written the old ways (before 2026-12-05), at m_pos: `[modifiers] Type Name(` (C# style), a constructor
    // named like its class `[modifiers] Name(`, or `name(params) {` with no word before it. An error OS2101 at its
    // first word that says what to write. `cls`: the class being read ("" outside one).
    [[noreturn]] void RefuseOldFunction(const std::string& cls) {
        const Token& at = Peek();
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && IsModifierWord(m_toks[i].text) && m_toks[i + 1].type == Tok::Ident &&
               m_toks[i + 1].line == at.line)
            ++i;
        // the words up to the name (the last word before '('): the result type, if any
        std::size_t name = i, j = i;
        while (m_toks[j].type == Tok::Ident && m_toks[j].line == at.line) { name = j; j = SkipTypeSuffix(j + 1); }
        const std::string fname = m_toks[name].text;
        if (!cls.empty() && fname == cls) throw ScriptError("error OS2101: " + OldConstructorMessage(cls, false, true), at.line, at.column);
        std::string type = name > i ? Spell(i, name) : std::string("void");
        if (type == "func" || type == "def" || type == "fn") type = "void";   // other languages' words, not result types
        CheckTypeWords(i, name);   // an old type word is named as such first
        throw ScriptError("error OS2101: " + OldFunctionMessage(fname, type, !cls.empty()), at.line, at.column);
    }

    // A C#-style method declaration like `void Update()` / `private void Start()`
    // is a run of >= 2 identifiers (modifiers + return type + name) ending in a
    // name immediately followed by '('. (A plain call `foo()` is a single ident.)
    bool IsTypedFunctionAhead() const {
        if (AwaitAhead() || EmitAhead()) return false;   // `await Load()`, `emit Died(5)` (design note 73)
        int idents = 0;
        std::size_t i = ScanIdentRun(m_pos, idents);
        return idents >= 2 && m_toks[i].type == Tok::LParen;
    }

    // Skip a C# type's generic arguments and array ranks at token `i` (just past
    // its identifier): List<int>, Dictionary<string, int>, int[], float[,].
    // Returns `i` unchanged when what follows isn't type syntax.
    std::size_t SkipTypeSuffix(std::size_t i) const {
        if (m_toks[i].type == Tok::Lt) {
            int depth = 0; std::size_t j = i;
            for (; m_toks[j].type != Tok::End; ++j) {
                const Tok t = m_toks[j].type;
                if (t == Tok::Lt) ++depth;
                else if (t == Tok::Gt) { if (--depth == 0) { ++j; break; } }
                else if (t != Tok::Ident && t != Tok::Comma && t != Tok::LBracket && t != Tok::RBracket) return i;
            }
            if (depth != 0) return i;
            i = j;
        }
        while (m_toks[i].type == Tok::LBracket) {
            std::size_t j = i + 1;
            while (m_toks[j].type == Tok::Comma) ++j;
            // `int[3] cells`: a fixed-size array type, as natively (the script's list does not keep the size)
            if (j == i + 1 && m_toks[j].type == Tok::Number && m_toks[j + 1].type == Tok::RBracket) ++j;
            if (m_toks[j].type != Tok::RBracket) break;
            i = j + 1;
        }
        return i;
    }
    // A run of identifiers (modifiers, a possibly generic / array type, a name).
    // The words stay on one line: the engine parser also ran on into the next line, so `var c` followed by a line
    // starting with a name took that name as the variable's (test_interpreter "declaration words stop").
    std::size_t ScanIdentRun(std::size_t i, int& idents) const {
        idents = 0;
        const int line = m_toks[i].line;
        while (m_toks[i].type == Tok::Ident && m_toks[i].line == line) { ++idents; ++i; i = SkipTypeSuffix(i); }
        return i;
    }
    // Consume such a run and return its last identifier (the declared name). The type words before the name are
    // checked (BuiltinTypeAt): `i32 x` or `unsigned x` is an error at the type's line and column.
    std::string ConsumeIdentRun(const char* what) {
        const std::size_t start = m_pos;
        const Token& first = Expect(Tok::Ident, what);
        std::string last = first.text;
        std::size_t lastAt = start;
        const int line = first.line;
        for (;;) {
            m_pos = SkipTypeSuffix(m_pos);
            if (!Check(Tok::Ident) || Peek().line != line) break;
            lastAt = m_pos;
            last = m_toks[m_pos++].text;
        }
        CheckTypeWords(start, lastAt);
        return last;
    }
    // The built-in type named by the words at token i: one word (`int`, `string_view`) or two (`unsigned int`,
    // `signed char`). Sets `name` and returns how many tokens it takes; 0 when token i is no built-in type word.
    // A name OkayScript no longer has (`i32`, `uint`, `String`) and a C++ spelling it does not have (`unsigned` or
    // `signed` alone, `long long`, `short int`, `long double`) are errors at that word's line and column (rule 19g).
    int BuiltinTypeAt(std::size_t i, std::string& name) const {
        const Token& t = m_toks[i];
        if (t.type != Tok::Ident) return 0;
        const std::string& w = t.text;
        if (RemovedTypeWord(w)) throw ScriptError(RemovedTypeMessage(w), t.line, t.column);
        const Token& n = m_toks[i + 1];
        const bool next = n.type == Tok::Ident && n.line == t.line;
        if (w == "signed" || w == "unsigned") {
            const bool ok = next && (n.text == "char" || (w == "unsigned" && (n.text == "short" || n.text == "int" || n.text == "long")));
            if (!ok)
                throw ScriptError(w == "signed"
                    ? "`signed` goes only before `char` in OkayScript (`signed char`): `short`, `int` and `long` are signed already"
                    : "`unsigned` needs `char`, `short`, `int` or `long` after it (`unsigned int`)", t.line, t.column);
            name = w + " " + n.text;
            return 2;
        }
        if (next && (w == "long" || w == "short") && (n.text == "long" || n.text == "int" || n.text == "double")) {
            const std::string both = w + " " + n.text;
            const char* write = both == "long long" ? "`long` (it is 64 bits already)" : both == "long double" ? "`double`"
                              : w == "short" ? "`short`" : "`long`";
            throw ScriptError("`" + both + "` is not a type in OkayScript: write " + write, t.line, t.column);
        }
        static const std::set<std::string> kWords = {"int", "long", "short", "float", "double", "bool", "char", "string",
                                                     "string_view", "void"};
        if (!kWords.count(w)) return 0;
        name = w;
        return 1;
    }
    // Check every type word in tokens [from, to) (a declaration's type with its generic arguments).
    void CheckTypeWords(std::size_t from, std::size_t to) const {
        std::string unused;
        for (std::size_t i = from; i < to; ++i)
            if (BuiltinTypeAt(i, unused) == 2) ++i;
    }

    // Shared by `function f(...)`, local functions and `function (..) { }` values: parse the parameter list
    // (params may be bare `a` or typed `int a`), the result type after `->` when `result` allows one, and the body.
    // `ref int n`: a script function gets a copy of a number or text, so a change could not reach the caller; the
    // VM refuses it rather than ignore the word (`ref this` stays: a script's objects are shared already). The native
    // compiler has `ref` parameters (the caller writes `F(ref x)`).
    void RefuseRefParameter() const {
        if (!Check(Tok::Ident) || Peek().text != "ref") return;
        const Token& n = m_toks[m_pos + 1];
        if (n.type != Tok::Ident || n.text == "this") return;   // `ref` alone is a parameter's name; `ref this` is fine
        throw ScriptError("`ref` parameters are not in script files yet: a script function gets a copy, so the change "
                          "would not reach the caller; return the new value instead (`n = F(n)`), or compile the "
                          "program with `okayscript run`", Peek().line, Peek().column);
    }
    FunctionDecl ParseParamsAndBody(bool result = false) {
        FunctionDecl decl;
        Expect(Tok::LParen, "'('");
        if (Check(Tok::Ident) && Peek().text == "ref" && m_toks[m_pos + 1].type == Tok::Ident &&
            m_toks[m_pos + 1].text == "this")
            decl.refThis = true;   // `ref this`: the method may change its object (design note 134)
        if (!Check(Tok::RParen)) {
            do {
                // `dt`, `float dt`, `List<int> xs`, `ref int n` — the last identifier is the name.
                const unsigned char pk = (unsigned char)(DeclKindAhead() & 0x0F);
                const auto item = ItemKindAhead();   // `List<int> xs`: its argument's items (design note 131)
                RefuseRefParameter();
                std::string p = ConsumeIdentRun("parameter");
                ExprPtr def;
                if (Match(Tok::Assign)) def = ParseExpression();   // `void Heal(int hp, int bonus = 2)`
                else if (!decl.defaults.empty() && decl.defaults.back())
                    throw ScriptError("parameter '" + p + "' needs a default too (ones with defaults come last)", Peek().line);
                for (const std::string& prev : decl.params)
                    if (prev == p) throw ScriptError("parameter '" + p + "' is already in this function", Peek().line);
                decl.params.push_back(p);
                decl.paramKinds.push_back(pk);
                if (const unsigned char items = CollectionItems(item.first, item.second)) {
                    decl.paramItems.resize(decl.params.size() - 1);
                    decl.paramItems.push_back(items);
                }
                decl.defaults.push_back(std::move(def));
            } while (Match(Tok::Comma));
        }
        Expect(Tok::RParen, "')'");
        if (Check(Tok::ResultArrow)) {
            const Token& arrow = m_toks[m_pos++];
            if (!result)
                throw ScriptError("a local function or a function value has no result type in a script file: leave out "
                                  "`-> type` (it returns what its `return` gives)", arrow.line, arrow.column);
            decl.returnKind = ParseResultType(arrow);
        }
        {   // the body: `await` is for an async function's body (or the top level), not a plain function's
            const int savedKind = m_fnKind;
            m_fnKind = m_asyncNext ? 2 : 1;
            decl.isAsync = m_asyncNext;
            m_asyncNext = false;
            struct Restore { int& k; int v; ~Restore() { k = v; } } restore{m_fnKind, savedKind};
            ItemScope items(m_itemVars);
            for (std::size_t i = 0; i < decl.params.size(); ++i) {   // a parameter hides an outer variable's type
                const unsigned char pi = i < decl.paramItems.size() ? decl.paramItems[i] : 0;
                m_itemVars.back()[decl.params[i]] = {(unsigned char)(pi & 0x0F), (pi & 0x20) != 0};
            }
            decl.body = ParseBlock();
        }
        return decl;
    }
    // ---- async, await and emit (design note 73) ----
    // A run of modifier words at m_pos that has `async` in it.
    bool AsyncModifierAhead() const {
        for (std::size_t i = m_pos; m_toks[i].type == Tok::Ident && IsModifierWord(m_toks[i].text); ++i)
            if (m_toks[i].text == "async") return true;
        return false;
    }
    // `await task`: the call __await(task), which the compiler turns into Op::Await.
    bool AwaitAhead() const {
        if (!Check(Tok::Ident) || Peek().text != "await") return false;
        const Token& n = m_toks[m_pos + 1];
        return n.line == Peek().line && (n.type == Tok::Ident || n.type == Tok::LParen);
    }
    ExprPtr ParseAwait() {
        const Token& w = m_toks[m_pos++];
        if (m_fnKind == 1)
            throw ScriptError("`await` only works in an `async function` (or at the top level of the script, where it "
                              "runs the tasks until this one ends)", w.line, w.column);
        auto call = std::make_unique<CallExpr>("__await");
        call->line = w.line;
        call->args.push_back(ParseUnary());
        call->argNames.push_back("");
        return call;
    }
    // `emit Died(args)` / `emit enemy.Died(args)`: the call __emit(event, args...), which checks that the value is an
    // event before it calls the handlers (Op::Emit).
    bool EmitAhead() const {
        if (!Check(Tok::Ident) || Peek().text != "emit") return false;
        const Token& n = m_toks[m_pos + 1];
        return n.line == Peek().line && n.type == Tok::Ident;
    }
    StmtPtr ParseEmit() {
        const Token& w = m_toks[m_pos++];
        const int line = w.line, col = w.column;
        ExprPtr e = ParseExpression();
        auto out = std::make_unique<CallExpr>("__emit");
        out->line = line;
        if (auto* c = dynamic_cast<CallExpr*>(e.get())) {
            for (const std::string& n : c->argNames)
                if (!n.empty()) throw ScriptError("`emit` passes its arguments in order, without names", line, col);
            auto target = std::make_unique<VarExpr>(c->name);
            target->emitTarget = true;
            out->args.push_back(std::move(target));
            for (auto& a : c->args) out->args.push_back(std::move(a));
        } else if (auto* m = dynamic_cast<MethodCallExpr*>(e.get())) {
            out->args.push_back(std::make_unique<MemberExpr>(std::move(m->obj), m->name, m->safe));
            for (auto& a : m->args) out->args.push_back(std::move(a));
        } else {
            throw ScriptError("`emit` raises an event with its arguments in parentheses: `emit Died(5)`, "
                              "`emit enemy.Hit(damage)`", line, col);
        }
        out->argNames.assign(out->args.size(), "");
        Match(Tok::Semicolon);
        auto st = std::make_unique<ExprStmt>(std::move(out));
        st->line = line;
        st->column = col;
        return st;
    }

    std::vector<StmtPtr> ParseBlock() {
        Expect(Tok::LBrace, "'{'");
        std::vector<StmtPtr> stmts;
        while (!Check(Tok::RBrace) && !Check(Tok::End)) stmts.push_back(ParseStatement());
        Expect(Tok::RBrace, "'}'");
        return stmts;
    }

    // A control-flow body: either a `{ ... }` block, or — to keep simple code short —
    // a single statement with no braces (C/JS style). So `if (hit) jump(8)` and
    // `while (alive) step()` both work without the ceremony of braces.
    std::vector<StmtPtr> ParseBlockOrStmt() {
        if (Check(Tok::LBrace)) return ParseBlock();
        return SingleStmt();
    }

    // The declared type + const-ness of the typed declaration starting at m_pos
    // (`const int MAX`, `public float speed`, `List<int> xs`). Generic / array
    // types (`int[]`, `List<int>`) hold anything.
    unsigned char DeclKindAhead() const {
        unsigned char kind = KAny, flags = 0;
        std::vector<std::pair<std::size_t, bool>> run;   // (token, has a generic / array suffix)
        // The words stay on one line, as in ScanIdentRun: `public int hp` then `public string name` on the next line
        // took string for hp's type (and refused `hp = 3`).
        for (std::size_t i = m_pos; m_toks[i].type == Tok::Ident && m_toks[i].line == m_toks[m_pos].line;) {
            const std::size_t next = SkipTypeSuffix(i + 1);
            run.push_back({i, next != i + 1});
            i = next;
        }
        for (std::size_t r = 0; r + 1 < run.size(); ++r) {   // everything before the name
            const std::string& w = m_toks[run[r].first].text;
            if (w == "const" || w == "readonly") flags |= KConst;
            else if (w == "static") flags |= KStatic;
            else if ((w == "signed" || w == "unsigned") && r + 2 < run.size() && !run[r + 1].second &&
                     TypeKind(w + " " + m_toks[run[r + 1].first].text)) {
                kind = TypeKind(w + " " + m_toks[run[r + 1].first].text);   // `unsigned int`, `signed char`: one type
                ++r;
            }
            else if (!run[r].second && TypeKind(w)) kind = TypeKind(w);
        }
        return (unsigned char)(kind | flags);
    }
    // The item type of a typed declaration of a list or map starting at m_pos (`List<int> xs`, `Map<string, long> m`):
    // its kind (KI32, KString, ...; KAny for any other item type), and whether it is a map. Design note 126: the value
    // given is wrapped in __typed_items, which converts and checks the items, as natively a List<int> holds ints.
    std::pair<unsigned char, bool> ItemKindAhead() const {
        std::size_t typeTok = 0, last = 0;
        int n = 0;
        for (std::size_t i = m_pos; m_toks[i].type == Tok::Ident && m_toks[i].line == m_toks[m_pos].line; i = SkipTypeSuffix(i + 1)) {
            typeTok = last;
            last = i;
            ++n;
        }
        if (n < 2) return {KAny, false};
        return ItemKindAt(typeTok);
    }
    // The item type of the type written at token typeTok (`List<int>`, `Map<string, long>`), as ItemKindAhead.
    std::pair<unsigned char, bool> ItemKindAt(std::size_t typeTok) const {
        const std::string& w = m_toks[typeTok].text;
        if ((w != "List" && w != "Map") || m_toks[typeTok + 1].type != Tok::Lt) return {KAny, false};
        std::size_t i = typeTok + 2;
        if (w == "Map") {   // the key: one word (or two: `unsigned int`), then ','
            while (m_toks[i].type == Tok::Ident) ++i;
            if (m_toks[i].type != Tok::Comma) return {KAny, true};
            ++i;
        }
        std::string item;
        for (; m_toks[i].type == Tok::Ident; ++i) item += (item.empty() ? "" : " ") + m_toks[i].text;
        if (m_toks[i].type != Tok::Gt) return {KAny, w == "Map"};
        return {(unsigned char)(TypeKind(item) & 0x0F), w == "Map"};
    }
    // `value` for a declaration of `List<T>` or `Map<K, V>` (ItemKindAhead): __typed_items(value, kind, isMap).
    static ExprPtr TypedItemsInit(ExprPtr init, std::pair<unsigned char, bool> item) {
        if (!init || (item.first == KAny && !item.second)) return init;
        auto call = std::make_unique<CallExpr>("__typed_items");
        call->line = init->line;
        call->args.push_back(std::move(init));
        call->args.push_back(std::make_unique<NumberExpr>((double)item.first));
        call->args.push_back(std::make_unique<BoolExpr>(item.second));
        return call;
    }
    // Catch the obvious mistakes while typing: `int lives = "three";`,
    // `string name = 5;`, `int half = 0.5;` (becomes 0).
    void CheckLiteralInit(unsigned char kind, const std::string& name, Expr* init, int line, int column) {
        const unsigned char t = CoarseKind(kind);
        if (!t || !init) return;
        const bool isStr = dynamic_cast<StringExpr*>(init) || dynamic_cast<InterpStringExpr*>(init);
        auto* num = dynamic_cast<NumberExpr*>(init);
        const bool isBool = dynamic_cast<BoolExpr*>(init) != nullptr;
        if ((t == KInt || t == KFloat || t == KBool) && isStr)
            m_semantic.push_back({line, "'" + name + "' is " + KindName(kind) + ", so it can't hold text", 0, column});
        else if (t == KString && (num || isBool))
            m_semantic.push_back({line, "'" + name + "' is a string: write the value in quotes", 0, column});
        else if (t == KInt && num && num->v != (double)(long long)num->v)
            m_semantic.push_back({line, "'" + name + "' is an int, so " + Fmt(num->v) + " becomes " +
                                        Fmt((double)(long long)num->v) + ". Use float for decimals", 1, column});
    }
    static std::string Fmt(double v) { std::ostringstream o; o << v; return o.str(); }

    // A C#-style typed local/field: a run of >= 2 identifiers (type + modifiers
    // + name) ending in '=' or ';' (e.g. `int score = 0;`, `Vector3 v;`).
    bool IsTypedVarDeclAhead() const {
        int idents = 0;
        std::size_t i = ScanIdentRun(m_pos, idents);
        if (idents < 2) return false;
        const Tok t = m_toks[i].type;
        // `int n` alone on its line is a declaration too (the line ends it).
        return t == Tok::Assign || t == Tok::Semicolon || t == Tok::Comma || IsAutoPropertyAt(i) ||
               t == Tok::End || t == Tok::RBrace || m_toks[i].line != m_toks[m_pos].line;
    }
    // `{ get; set; }` / `{ get; private set; }` right after a declared name.
    bool IsAutoPropertyAt(std::size_t i) const {
        if (m_toks[i].type != Tok::LBrace || m_toks[i + 1].type != Tok::Ident) return false;
        static const std::set<std::string> kAcc = {"get", "set", "init", "private", "protected", "internal", "public"};
        for (++i; m_toks[i].type != Tok::RBrace; ++i) {
            if (m_toks[i].type == Tok::Semicolon) continue;
            if (m_toks[i].type != Tok::Ident || !kAcc.count(m_toks[i].text)) return false;
        }
        return true;
    }
    void SkipAutoPropertyBody() {
        if (!IsAutoPropertyAt(m_pos)) return;
        while (!Check(Tok::RBrace)) ++m_pos;
        ++m_pos;
    }
    // The visibility word among a member's modifiers (owner point 3, design note 75): 1 public, 2 internal (any code of
    // the script file), 0 private (none written, or `private`: the class's own code). `protected` is refused, as in
    // module files: a class's own code already includes the classes that extend it.
    int MemberVisibility() const {
        int idents = 0;
        const std::size_t end = ScanIdentRun(m_pos, idents);
        int vis = -1;
        for (std::size_t i = m_pos; i < end; ++i) {
            if (m_toks[i].type != Tok::Ident) continue;
            const std::string& w = m_toks[i].text;
            if (w == "protected")
                throw ScriptError("error OS2191: `protected` would mean \"seen by the classes that extend this one\", which "
                                  "`private` already gives here (a class's own code includes the classes that extend it): "
                                  "write `private` (the default for a member), `internal` (this script file) or `public`",
                                  m_toks[i].line, m_toks[i].column);
            const int v = w == "public" ? 1 : w == "internal" ? 2 : w == "private" ? 0 : -1;
            if (v < 0) continue;
            if (vis >= 0)
                throw ScriptError("error OS2192: one visibility word is enough", m_toks[i].line, m_toks[i].column);
            vis = v;
        }
        return vis < 0 ? 0 : vis;
    }
    bool HasPublicModifier() const { return MemberVisibility() == 1; }
    // A field's or a method's visibility from MemberVisibility.
    template <class Def> static void SetVisibility(Def& d, int vis) {
        d.isPublic = vis == 1;
        d.isInternal = vis == 2;
    }
    // `class Item { fields, constructors, methods }`. No base type: this is data,
    // not the component. `static` and `const` aren't supported on these yet.
    void ParseUserClass() {
        StmtNestGuard guard(m_stmtNesting, *this);
        while (Check(Tok::Ident) && Peek().text != "class" && Peek().text != "struct") ++m_pos;
        const bool isStruct = Expect(Tok::Ident, "'class'").text == "struct";
        const int line = Peek().line;
        const std::string name = Expect(Tok::Ident, "class name").text;
        m_pos = SkipTypeSuffix(m_pos);
        if (m_classes.count(name))
            throw ScriptError("there's already a class named '" + name + "'", line);
        UserClass cls;
        cls.name = name;
        cls.isStruct = isStruct;
        if (Match(Tok::Colon)) {   // class Dog : Animal (a plain class it extends)
            cls.base = Expect(Tok::Ident, "base class").text;
            m_pos = SkipTypeSuffix(m_pos);
            if (!m_userClasses.count(cls.base)) throw ScriptError(name + " can't extend '" + cls.base + "': it is not a class in this file", line);
            if (cls.base == name) throw ScriptError(name + " can't extend itself", line);
        }
        Expect(Tok::LBrace, "'{'");
        auto addField = [&](std::string fname, unsigned char kind, int vis, ExprPtr init, bool isStatic,
                            unsigned char items = 0) {
            auto& list = isStatic ? cls.staticFields : cls.fields;
            for (auto& f : list)
                if (f.name == fname) throw ScriptError(name + " already has a field named '" + fname + "'", Peek().line);
            FieldDef fd;
            fd.name = std::move(fname);
            fd.kind = (unsigned char)(kind & 0x0F);
            fd.items = items;
            SetVisibility(fd, isStatic ? 1 : vis);
            fd.init = std::move(init);
            list.push_back(std::move(fd));
        };
        while (!Check(Tok::RBrace) && !Check(Tok::End)) {
            SkipAttributes();
            if (Check(Tok::RBrace) || Check(Tok::End)) break;
            if (Match(Tok::Semicolon)) continue;
            if (IsClassAhead()) {
                if (ClassHasBase()) throw ScriptError("a class inside " + name + " can't have a base type", Peek().line);
                ParseUserClass();
                continue;
            }
            if (IsEnumAhead()) { SkipEnumDecl(); continue; }
            // `public event Died`: each object gets its own event; `obj.Died += f` listens, `obj.Died(x)` raises it.
            if (IsEventDeclAhead()) {
                const int pub = MemberVisibility();
                while (Peek().text != "event") ++m_pos;
                ++m_pos;
                const std::string ename = ConsumeIdentRun("event name");
                Match(Tok::Semicolon);
                auto ev = std::make_unique<MapExpr>();
                ev->keys.push_back("__event");
                ev->values.push_back(std::make_unique<StringExpr>(name + "." + ename));
                ev->keys.push_back("__subs");
                ev->values.push_back(std::make_unique<ArrayExpr>());
                addField(ename, KAny, pub, std::move(ev), false);
                continue;
            }
            const int vis = MemberVisibility();  // design note 75
            const bool isPublic = vis == 1;
            const bool isAsync = AsyncModifierAhead();   // `async function` (design note 73)
            unsigned char flags = DeclKindAhead();
            // `public var hp = 3`, `static function Make()`: modifiers before `var` or `function` (a run of words
            // that does not end in a name). Read them here and step over them.
            {
                int idents = 0;
                const std::size_t end = ScanIdentRun(m_pos, idents);
                if (idents > 0 && (m_toks[end].type == Tok::Var || m_toks[end].type == Tok::Function)) {
                    for (std::size_t i = m_pos; i < end; ++i) {
                        const std::string& w = m_toks[i].text;
                        if (w == "static") flags |= KStatic;
                        else if (w == "const" || w == "readonly") flags |= KConst;
                    }
                    m_pos = end;
                }
            }
            const bool isStatic = (flags & KStatic) != 0;
            if (flags & KConst)
                throw ScriptError("plain classes can't have const fields yet", Peek().line);
            // `public static V2 operator +(V2 a, V2 b) { ... }`: a static method named "operator+".
            if (IsOperatorAhead()) {
                while (!(Check(Tok::Ident) && Peek().text == "operator")) ++m_pos;
                ++m_pos;
                const Tok opTok = Peek().type;
                ++m_pos;
                std::string opName = std::string("operator") + OperatorText(opTok);
                MethodDef md;
                md.decl = ParseParamsAndBody();
                md.decl.name = name + "." + opName;
                md.isPublic = true;
                if (md.decl.params.size() != 2) throw ScriptError(opName + " takes two values", Peek().line);
                cls.staticMethods[opName] = std::move(md);
                continue;
            }
            // `public int Hp { get { return hp; } set { hp = value; } }` (or `get => expr;`): a property.
            if (IsPropertyAhead()) {
                const std::string pname = ConsumeIdentRun("property name");
                Expect(Tok::LBrace, "'{'");
                while (!Check(Tok::RBrace) && !Check(Tok::End)) {
                    int accVis = vis;  // `private set`: an accessor's own visibility, no wider than the property's
                    while (Check(Tok::Ident) && Peek().text != "get" && Peek().text != "set") {
                        const Token& w = Peek();
                        const int v = w.text == "public" ? 1 : w.text == "internal" ? 2 : w.text == "private" ? 0 : -1;
                        if (w.text == "protected") MemberVisibility();  // refused there (OS2191)
                        if (v >= 0) {
                            auto rank = [](int x) { return x == 1 ? 2 : x == 2 ? 1 : 0; };
                            if (rank(v) > rank(vis))
                                throw ScriptError("error OS2192: an accessor can be less visible than its property, not more: `" +
                                                  pname + "` is " + (vis == 1 ? "public" : vis == 2 ? "internal" : "private"),
                                                  w.line, w.column);
                            accVis = v;
                        }
                        ++m_pos;
                    }
                    const std::string acc = Expect(Tok::Ident, "'get' or 'set'").text;
                    MethodDef md;
                    SetVisibility(md, accVis);
                    if (acc == "set") md.decl.params.push_back("value"), md.decl.paramKinds.push_back(0), md.decl.defaults.emplace_back();
                    if (Match(Tok::Arrow)) {
                        ExprPtr e = ParseExpression();
                        if (acc == "get") md.decl.body.push_back(std::make_unique<ReturnStmt>(std::move(e)));
                        else md.decl.body.push_back(std::make_unique<ExprStmt>(std::move(e)));
                        Match(Tok::Semicolon);
                    } else {
                        md.decl.body = ParseBlock();
                    }
                    md.decl.name = name + "." + acc + "_" + pname;
                    cls.methods[acc + "_" + pname] = std::move(md);
                }
                Expect(Tok::RBrace, "'}'");
                continue;
            }
            {   // `constructor(params) { }` and `destructor() { }` (2026-12-05), after any modifiers
                std::size_t i = m_pos;
                while (m_toks[i].type == Tok::Ident && IsModifierWord(m_toks[i].text)) ++i;
                const Token& w = m_toks[i];
                if (w.type == Tok::Ident && (w.text == "constructor" || w.text == "destructor") && m_toks[i + 1].type == Tok::LParen) {
                    bool visWritten = false;
                    for (std::size_t k = m_pos; k < i; ++k)
                        visWritten = visWritten || m_toks[k].text == "public" || m_toks[k].text == "private" ||
                                     m_toks[k].text == "internal";
                    m_pos = i + 1;
                    const bool ctor = w.text == "constructor";
                    if (isStatic) throw ScriptError("a " + w.text + " cannot be `static`", w.line, w.column);
                    MethodDef md;
                    md.decl = ParseParamsAndBody();
                    // design note 75: a constructor has a visibility like any member (private: only the class's own
                    // code makes objects with it); a destructor runs wherever the object ends, so it has none
                    if (!ctor && visWritten)
                        throw ScriptError("error OS2192: a destructor has no visibility: it runs wherever the object ends; "
                                          "leave the word out", w.line, w.column);
                    SetVisibility(md, ctor ? vis : 1);
                    md.decl.name = name + "." + w.text;
                    if (ctor) {
                        const int arity = (int)md.decl.params.size();
                        if (cls.ctors.count(arity))
                            throw ScriptError(name + " already has a constructor that takes " + std::to_string(arity) +
                                              (arity == 1 ? " value" : " values"), w.line, w.column);
                        cls.ctors.emplace(arity, std::move(md));
                    } else {
                        if (!md.decl.params.empty())
                            throw ScriptError("a destructor takes no parameters: `destructor() { ... }`", w.line, w.column);
                        if (cls.methods.count("~")) throw ScriptError(name + " already has a destructor", w.line, w.column);
                        cls.methods.emplace("~", std::move(md));   // "~": no method can have that name
                    }
                    continue;
                }
            }
            if (IsTypedFunctionAhead() || IsBareFunctionAhead()) RefuseOldFunction(name);
            if (Check(Tok::Function)) {
                const Token nameTok = m_toks[m_pos + 1];
                const std::string& nm = nameTok.text;
                if (nm == name || nm == "constructor" || nm == "destructor")
                    throw ScriptError(nm == name ? "error OS2101: " + OldConstructorMessage(nm, false, true)
                                                 : "a " + nm + " is written without `function`: `" + nm + "(...) { ... }`",
                                      nameTok.line, nameTok.column);
                std::string mname;
                m_asyncNext = isAsync;
                FunctionDecl decl = ParseFunction(mname);
                MethodDef md;
                md.decl = std::move(decl);
                SetVisibility(md, vis);
                if (isStatic) {
                    if (cls.staticMethods.count(mname))
                        throw ScriptError(name + " already has a static method named '" + mname + "'", Peek().line);
                    md.decl.name = name + "." + mname;
                    md.isPublic = true;
                    cls.staticMethods.emplace(mname, std::move(md));
                    continue;
                }
                if (cls.methods.count(mname))
                    throw ScriptError(name + " already has a method named '" + mname + "'", Peek().line);
                cls.methods.emplace(mname, std::move(md));
                continue;
            }
            if (Check(Tok::Var) || IsTypedVarDeclAhead()) {
                const bool isVarWord = Match(Tok::Var);
                const unsigned char kind = Check(Tok::Ident) ? flags : KAny;
                const auto item = isVarWord ? std::make_pair((unsigned char)KAny, false) : ItemKindAhead();
                const unsigned char items = CollectionItems(item.first, item.second);   // design notes 131, 135 (static too)
                const int declLine = Peek().line;
                std::string fname = ConsumeIdentRun("field name");
                SkipAutoPropertyBody();
                ExprPtr init;
                int initCol = Peek().column;
                if (Match(Tok::Assign)) { initCol = Peek().column; init = ParseInitializer(isVarWord); }
                CheckLiteralInit(kind, fname, init.get(), declLine, initCol);
                addField(std::move(fname), kind, vis, std::move(init), isStatic, items);
                while (Match(Tok::Comma)) {
                    std::string n2 = Expect(Tok::Ident, "field name").text;
                    ExprPtr i2;
                    int col2 = Peek().column;
                    if (Match(Tok::Assign)) { col2 = Peek().column; i2 = ParseExpression(); }
                    CheckLiteralInit(kind, n2, i2.get(), declLine, col2);
                    addField(std::move(n2), kind, vis, std::move(i2), isStatic, items);
                }
                Match(Tok::Semicolon);
                continue;
            }
            {
                const Token& t = Peek();
                const std::string what = t.type == Tok::Ident || !t.text.empty() ? "'" + t.text + "'" : std::string(TokName(t.type));
                throw ScriptError(what + " doesn't start a field, method, constructor or property of class " + name +
                                  " (write `var name = value`, `function name() { }` or `Type name`)", t.line, t.column);
            }
        }
        Expect(Tok::RBrace, "'}'");
        Match(Tok::Semicolon);
        if (cls.isStruct) {   // design note 134: a method without `ref this` reads the struct and may not change it
            std::vector<std::string> fieldNames, refMethods;
            for (const FieldDef& f : cls.fields) fieldNames.push_back(f.name);
            for (const auto& kv : cls.methods)
                if (kv.second.decl.refThis) refMethods.push_back(kv.first);
            for (auto& kv : cls.methods)
                if (!kv.second.decl.refThis && kv.first != "~" && kv.first.compare(0, 4, "set_") != 0) {
                    kv.second.decl.selfFields = fieldNames;
                    kv.second.decl.selfRefMethods = refMethods;
                }
        }
        m_classes.emplace(name, std::move(cls));
    }

    // `... operator +(` inside a class.
    bool IsOperatorAhead() const {
        for (std::size_t i = m_pos; m_toks[i].type == Tok::Ident; ++i)
            if (m_toks[i].text == "operator") {
                const Tok t = m_toks[i + 1].type;
                return OperatorText(t)[0] != '?' && m_toks[i + 2].type == Tok::LParen;
            }
        return false;
    }
    // The operators a class may define (operator+ ...), as written; "?" for any other token. The text comes from
    // TokName, the lexer's one table of token spellings ("'+'" without its quotes).
    static std::string OperatorText(Tok t) {
        switch (t) {
            case Tok::Plus: case Tok::Minus: case Tok::Star: case Tok::Slash: case Tok::Percent:
            case Tok::Eq: case Tok::Ne: case Tok::Lt: case Tok::Gt: case Tok::Le: case Tok::Ge: break;
            default: return "?";
        }
        const std::string s = TokName(t);
        return s.substr(1, s.size() - 2);
    }
    // `[modifiers] Type Name { get ...` / `{ set ...` with a body or `=>` (not the `{ get; set; }` auto form).
    bool IsPropertyAhead() const {
        int idents = 0;
        std::size_t i = ScanIdentRun(m_pos, idents);
        if (idents < 2 || m_toks[i].type != Tok::LBrace || IsAutoPropertyAt(i)) return false;
        std::size_t j = i + 1;
        while (m_toks[j].type == Tok::Ident && m_toks[j].text != "get" && m_toks[j].text != "set") ++j;
        return m_toks[j].type == Tok::Ident && (m_toks[j + 1].type == Tok::LBrace || m_toks[j + 1].type == Tok::Arrow);
    }

    // Blocks, statements and lambdas nest by recursion: cap it so thousands of them are a parse error, not a stack
    // overflow (the editor parses on every key press).
    static constexpr int kMaxStatementNesting = 200;
    struct StmtNestGuard {
        int& n;
        StmtNestGuard(int& d, const ParserImpl& p) : n(d) {
            if (n >= kMaxStatementNesting)
                throw ScriptError("parse error: blocks nested too deeply (more than " + std::to_string(kMaxStatementNesting) +
                                  " levels)", p.Peek().line, p.Peek().column);
            ++n;
        }
        ~StmtNestGuard() { --n; }
    };
    StmtPtr ParseStatement() {
        StmtNestGuard guard(m_stmtNesting, *this);
        const int line = Peek().line, column = Peek().column;
        StmtPtr s = ParseStatementInner();
        if (s && s->line == 0) s->line = line;
        if (s && s->column == 0 && s->line == line) s->column = column;
        return s;
    }
    StmtPtr ParseStatementInner() {
        // `rows: for ..`: a loop's name, for `break rows` and `continue rows` (design note 137, as natively)
        if (Check(Tok::Ident) && m_toks[m_pos + 1].type == Tok::Colon && m_toks[m_pos + 1].line == Peek().line &&
            Peek().text != "default" && Peek().text != "case") {
            const Token name = m_toks[m_pos];
            m_pos += 2;
            const Token& next = Peek();
            const bool loop = next.type == Tok::For || next.type == Tok::While || AtRepeat() ||
                              (next.type == Tok::Ident && (next.text == "foreach" || next.text == "do"));
            if (!loop)
                throw ScriptError("error OS2260: `" + name.text + ":` names a loop: `for`, `foreach`, `while`, `do` or "
                                  "`repeat` comes after it, found '" + (next.text.empty() ? std::string(TokName(next.type)) : next.text) + "'",
                                  name.line, name.column);
            StmtPtr s = ParseStatementInner();
            if (auto* w = dynamic_cast<WhileStmt*>(s.get())) w->label = name.text;
            else if (auto* d = dynamic_cast<DoWhileStmt*>(s.get())) d->label = name.text;
            else if (auto* f = dynamic_cast<ForStmt*>(s.get())) f->label = name.text;
            else if (auto* e = dynamic_cast<ForEachStmt*>(s.get())) e->label = name.text;
            else if (auto* b = dynamic_cast<BlockStmt*>(s.get()); b && !b->body.empty()) {   // a loop wrapped in a block
                if (auto* fe = dynamic_cast<ForEachStmt*>(b->body.back().get())) fe->label = name.text;
                else if (auto* fo = dynamic_cast<ForStmt*>(b->body.back().get())) fo->label = name.text;
            }
            return s;
        }
        if (AtRepeat()) return ParseRepeat();   // owner point 6, design note 125
        if (EmitAhead()) return ParseEmit();   // design note 73
        // yield return <expr>; / yield break;  (coroutines)
        if (Check(Tok::Ident) && Peek().text == "yield" && m_toks[m_pos + 1].line == Peek().line &&
            m_toks[m_pos + 1].type != Tok::Assign && m_toks[m_pos + 1].type != Tok::LParen) {
            ++m_pos;
            if (Match(Tok::Break)) { Match(Tok::Semicolon); return std::make_unique<ReturnStmt>(nullptr); }
            if (!Check(Tok::Return)) {   // `yield value;`: a generator step
                if (m_fnKind == 2)
                    throw ScriptError("an async function cannot `yield` values: return its result, and `await` it",
                                      m_toks[m_pos - 1].line, m_toks[m_pos - 1].column);
                auto st = std::make_unique<YieldStmt>();
                st->generator = true;
                if (!Check(Tok::Semicolon) && !Check(Tok::RBrace)) st->e = ParseExpression();
                Match(Tok::Semicolon);
                return st;
            }
            Expect(Tok::Return, "'return' after 'yield'");
            auto st = std::make_unique<YieldStmt>();
            if (!Check(Tok::Semicolon) && !Check(Tok::RBrace)) st->e = ParseExpression();
            Match(Tok::Semicolon);
            return st;
        }
        // throw <expr>;  — raise an error caught by an enclosing try/catch.
        if (Check(Tok::Ident) && Peek().text == "throw") {
            ++m_pos;
            ExprPtr e = Check(Tok::Semicolon) ? nullptr : ParseExpression();
            Match(Tok::Semicolon);
            return std::make_unique<ThrowStmt>(std::move(e));
        }
        // try { ... } catch (e) { ... }  (catch clause optional)
        if (Check(Tok::Ident) && Peek().text == "try") {
            ++m_pos;
            auto st = std::make_unique<TryStmt>();
            st->body = ParseBlock();
            if (Check(Tok::Ident) && Peek().text == "catch") {
                ++m_pos;
                st->hasCatch = true;
                if (Match(Tok::LParen)) {            // optional `(e)` binding
                    Match(Tok::Var);
                    if (Check(Tok::Ident)) {
                        st->catchVar = m_toks[m_pos++].text;
                        if (Check(Tok::Ident)) { st->catchVar = m_toks[m_pos++].text; st->typedCatch = true; }   // typed
                    }
                    Expect(Tok::RParen, "')'");
                }
                st->catchB = ParseBlock();
            }
            if (Check(Tok::Ident) && Peek().text == "finally") {
                ++m_pos;
                st->hasFinally = true;
                st->finallyB = ParseBlock();
            }
            return st;
        }
        // `import okay.async`: the native compiler's async library, which the VM has built in (nothing to load)
        if (Check(Tok::Ident) && Peek().text == "import" && m_toks[m_pos + 1].type == Tok::Ident &&
            m_toks[m_pos + 1].text == "okay.async" && m_toks[m_pos + 1].line == Peek().line) {
            m_pos += 2;
            Match(Tok::Semicolon);
            return std::make_unique<BlockStmt>();
        }
        // `import okay.math [as m]`: a standard library module the VM has (U-16; the runtime's `library` answers it,
        // and names the ones it has when it has no such module)
        if (Check(Tok::Ident) && Peek().text == "import" && m_toks[m_pos + 1].type == Tok::Ident &&
            m_toks[m_pos + 1].line == Peek().line && m_toks[m_pos + 1].text.compare(0, 5, "okay.") == 0 &&
            m_toks[m_pos + 1].text.size() > 5) {
            ++m_pos;
            auto st = std::make_unique<ImportStmt>();
            st->path = m_toks[m_pos++].text;
            st->library = true;
            st->alias = st->path.substr(st->path.rfind('.') + 1);
            if (Check(Tok::Ident) && Peek().text == "as") { ++m_pos; st->alias = Expect(Tok::Ident, "module name after 'as'").text; }
            Match(Tok::Semicolon);
            return st;
        }
        // `import util` (a module file's import) would read as a variable `util` of a type `import`: refuse it
        if (Check(Tok::Ident) && Peek().text == "import" && m_toks[m_pos + 1].type == Tok::Ident &&
            m_toks[m_pos + 1].line == Peek().line) {
            throw ScriptError("`import " + m_toks[m_pos + 1].text + "` names a module, which `okayscript run` compiles; "
                              "a script file imports another script by its path: `import \"file.okay\" as name`",
                              Peek().line, Peek().column);
        }
        // import "file.okay" [as name]
        if (Check(Tok::Ident) && Peek().text == "import" && m_toks[m_pos + 1].type == Tok::String) {
            ++m_pos;
            auto st = std::make_unique<ImportStmt>();
            st->path = m_toks[m_pos++].text;
            if (Check(Tok::Ident) && Peek().text == "as") { ++m_pos; st->alias = Expect(Tok::Ident, "module name after 'as'").text; }
            else {
                std::string stem = st->path;
                const auto slash = stem.find_last_of("/\\");
                if (slash != std::string::npos) stem = stem.substr(slash + 1);
                const auto dot = stem.find('.');
                if (dot != std::string::npos) stem = stem.substr(0, dot);
                for (char& ch : stem) if (!std::isalnum((unsigned char)ch)) ch = '_';
                if (stem.empty() || std::isdigit((unsigned char)stem[0]))
                    throw ScriptError("import: give the module a name with `as` (\"" + st->path + "\" has no usable name)", Peek().line);
                st->alias = stem;
            }
            Match(Tok::Semicolon);
            return st;
        }
        // var [a, b] = list / var {x, y} = map; and [a, b] = [b, a] (assignment)
        if (Check(Tok::Var) && (m_toks[m_pos + 1].type == Tok::LBracket || m_toks[m_pos + 1].type == Tok::LBrace)) {
            ++m_pos;
            return ParseDestructure(true);
        }
        if (Check(Tok::LBracket) && IsDestructureAssignAhead()) return ParseDestructure(false);
        // C#-style: foreach (var item in collection) { ... }
        if (Check(Tok::Ident) && Peek().text == "foreach") {
            ++m_pos;
            Expect(Tok::LParen, "'('");
            Match(Tok::Var);
            if ((Check(Tok::LBracket) || Check(Tok::LBrace)) && IsUnpackLoopAhead()) return ParseUnpackLoop(true);
            const bool kvType = Check(Tok::Ident) && Peek().text == "KeyValuePair";
            std::string var = ConsumeIdentRun("loop variable");   // `var x`, `int x`, `KeyValuePair<K, V> kv`
            Expect(Tok::In, "'in'");
            auto fe = std::make_unique<ForEachStmt>();
            fe->var = var;
            ParseLoopSource(*fe);   // a collection, or a range `a..b`
            Expect(Tok::RParen, "')'");
            // Over a dictionary, items are {Key, Value} pairs when the loop says so
            // (KeyValuePair<K, V> kv, or kv.Key / kv.Value in the body); otherwise
            // the keys, as OkayScript always did.
            const std::size_t bodyStart = m_pos;
            fe->body = ParseBlockOrStmt();
            fe->pairs = kvType;
            for (std::size_t i = bodyStart; i < m_pos && !fe->pairs; ++i)
                if (m_toks[i].type == Tok::Ident && (m_toks[i].text.rfind(var + ".Key", 0) == 0 || m_toks[i].text.rfind(var + ".Value", 0) == 0))
                    fe->pairs = true;
            return fe;
        }
        // do { body } while (cond);
        if (Check(Tok::Ident) && Peek().text == "do") {
            ++m_pos;
            auto st = std::make_unique<DoWhileStmt>();
            st->body = ParseBlock();
            if (!(Check(Tok::While) || (Check(Tok::Ident) && Peek().text == "while")))
                throw ScriptError("parse error: expected 'while' after do-block", Peek().line, Peek().column);
            ++m_pos;   // 'while'
            Expect(Tok::LParen, "'('");
            st->cond = ParseExpression();
            Expect(Tok::RParen, "')'");
            Match(Tok::Semicolon);
            return st;
        }
        // C#-style: switch (expr) { case A: ...; break; default: ...; }
        if (Check(Tok::Ident) && Peek().text == "switch") {
            ++m_pos;
            Expect(Tok::LParen, "'('");
            auto sw = std::make_unique<SwitchStmt>();
            sw->subject = ParseExpression();
            Expect(Tok::RParen, "')'");
            Expect(Tok::LBrace, "'{'");
            while (!Check(Tok::RBrace) && !Check(Tok::End)) {
                SwitchStmt::Case c;
                if (Check(Tok::Ident) && Peek().text == "case") {
                    ++m_pos; c.match = ParseExpression();
                    while (Match(Tok::Comma)) {   // `case 1, 2:` (as natively): case 1 with no statements shares case 2's
                        sw->cases.push_back(std::move(c));
                        c = SwitchStmt::Case{};
                        c.match = ParseExpression();
                    }
                    Expect(Tok::Colon, "':'");
                } else if (Check(Tok::Ident) && Peek().text == "default") {
                    ++m_pos; c.isDefault = true; Expect(Tok::Colon, "':'");
                } else {
                    throw ScriptError("parse error: expected 'case' or 'default' in switch", Peek().line, Peek().column);
                }
                while (!Check(Tok::RBrace) && !Check(Tok::End) &&
                       !(Check(Tok::Ident) && (Peek().text == "case" || Peek().text == "default")))
                    c.body.push_back(ParseStatement());
                sw->cases.push_back(std::move(c));
            }
            Expect(Tok::RBrace, "'}'");
            return sw;
        }
        // `function helper(a, b) { ... }` inside a body: a local function. It is a lambda in a local variable, so it
        // sees (and keeps) the locals around it, and is gone when the body ends.
        if (Check(Tok::Function) && m_toks[m_pos + 1].type == Tok::Ident && m_toks[m_pos + 2].type == Tok::LParen) {
            ++m_pos;
            std::string name = m_toks[m_pos++].text;
            if (name.find('.') != std::string::npos)
                throw ScriptError("a local function needs a plain name, not '" + name + "'", Prev().line, Prev().column);
            return std::make_unique<VarDeclStmt>(name, LambdaFromFunction());
        }
        if (IsEventDeclAhead()) return ParseEventDecl();
        const bool isVar = Match(Tok::Var);
        if (isVar || IsTypedVarDeclAhead()) {
            // `int x`, `const float y`, `public string name`: the type and const-ness
            // are kept (they're enforced at runtime); the name is the last identifier.
            const unsigned char kind = isVar ? KAny : DeclKindAhead();
            const auto item = isVar ? std::make_pair((unsigned char)KAny, false) : ItemKindAhead();
            const int declLine = Peek().line;
            std::string name = ConsumeIdentRun("variable name");
            SkipAutoPropertyBody();   // public int Lives { get; set; } = 3;
            ExprPtr init;
            int initCol = Peek().column;
            if (Match(Tok::Assign)) { initCol = Peek().column; init = TypedItemsInit(ParseInitializer(isVar), item); }
            CheckLiteralInit(kind, name, init.get(), declLine, initCol);
            NoteItems(name, item, init.get());
            if (!Check(Tok::Comma)) { EndStatement(); return std::make_unique<VarDeclStmt>(name, std::move(init), kind); }
            auto multi = std::make_unique<MultiStmt>();   // int a = 1, b = 2;
            multi->list.push_back(std::make_unique<VarDeclStmt>(name, std::move(init), kind));
            while (Match(Tok::Comma)) {
                std::string n2 = Expect(Tok::Ident, "variable name").text;
                ExprPtr i2;
                int col2 = Peek().column;
                if (Match(Tok::Assign)) { col2 = Peek().column; i2 = TypedItemsInit(ParseExpression(), item); }
                CheckLiteralInit(kind, n2, i2.get(), declLine, col2);
                NoteItems(n2, item, i2.get());
                multi->list.push_back(std::make_unique<VarDeclStmt>(n2, std::move(i2), kind));
            }
            Match(Tok::Semicolon);
            return multi;
        }
        if (Match(Tok::If)) {
            Expect(Tok::LParen, "'('");
            auto cond = ParseExpression();
            Expect(Tok::RParen, "')'");
            auto st = std::make_unique<IfStmt>();
            st->cond = std::move(cond);
            st->thenB = ParseBlockOrStmt();
            if (Match(Tok::Else)) st->elseB = Check(Tok::If) ? SingleStmt() : ParseBlockOrStmt();
            return st;
        }
        if (Match(Tok::While)) {
            Expect(Tok::LParen, "'('");
            auto cond = ParseExpression();
            Expect(Tok::RParen, "')'");
            auto st = std::make_unique<WhileStmt>();
            st->cond = std::move(cond);
            st->body = ParseBlockOrStmt();
            return st;
        }
        if (Match(Tok::For)) {
            // for [i, x] in enumerate(xs) { ... } / for {name, hp} in players { ... }: each item unpacked
            if ((Check(Tok::LBracket) || Check(Tok::LBrace)) && IsUnpackLoopAhead()) return ParseUnpackLoop(false);
            // foreach form: for x in <array> { ... }
            if (Check(Tok::Ident)) {
                std::size_t save = m_pos;
                std::string var = m_toks[m_pos++].text;
                if (Match(Tok::In)) {
                    auto fe = std::make_unique<ForEachStmt>();
                    fe->var = var;
                    ParseLoopSource(*fe);   // a collection, or a range `a..b` (round E6, as natively)
                    fe->body = ParseBlockOrStmt();
                    return fe;
                }
                m_pos = save; // not foreach; fall back to C-style for
            }
            Expect(Tok::LParen, "'('");
            auto st = std::make_unique<ForStmt>();
            // init: a var declaration (var or typed), an expression, or empty.
            if (!Match(Tok::Semicolon)) {
                const bool isVar = Match(Tok::Var);
                if (isVar || IsTypedVarDeclAhead()) {
                    const unsigned char kind = isVar ? (unsigned char)KAny : DeclKindAhead();
                    std::string name = ConsumeIdentRun("variable name");
                    ExprPtr in;
                    if (Match(Tok::Assign)) in = ParseExpression();
                    auto decl = std::make_unique<VarDeclStmt>(name, std::move(in), kind);
                    decl->loopInit = true;
                    st->init = std::move(decl);
                } else {
                    st->init = std::make_unique<ExprStmt>(ParseExpression());
                }
                Expect(Tok::Semicolon, "';'");
            }
            // condition (optional).
            if (!Check(Tok::Semicolon)) st->cond = ParseExpression();
            Expect(Tok::Semicolon, "';'");
            // step (optional).
            if (!Check(Tok::RParen)) st->step = ParseExpression();
            Expect(Tok::RParen, "')'");
            st->body = ParseBlockOrStmt();
            return st;
        }
        if (Match(Tok::Return)) {
            ExprPtr e;
            if (!Check(Tok::Semicolon) && !Check(Tok::RBrace)) e = ParseExpression();
            Match(Tok::Semicolon);
            return std::make_unique<ReturnStmt>(std::move(e));
        }
        if (Check(Tok::Break) || Check(Tok::Continue)) {   // `break rows` names the loop (design note 137)
            const Token& w = m_toks[m_pos++];
            std::string label;
            if (Check(Tok::Ident) && Peek().line == w.line) label = m_toks[m_pos++].text;
            Match(Tok::Semicolon);
            if (w.type == Tok::Break) { auto b = std::make_unique<BreakStmt>(); b->label = std::move(label); return b; }
            auto c = std::make_unique<ContinueStmt>();
            c->label = std::move(label);
            return c;
        }
        auto e = ParseExpression();
        EndStatement();
        return std::make_unique<ExprStmt>(std::move(e));
    }

    // `repeat N { }` and `repeat { } until (c)` (owner point 6), as the native compiler reads them (ModuleParser.cpp,
    // AtRepeat; design notes 112 and 125). `repeat` starts a loop only at the start of a statement and followed, on the
    // same line, by `{` or the start of a count: a number, a name (not `in`), `-`, `~`, or a `(` when a `{` outside
    // brackets comes later on that line before any `=`. So `repeat` stays a usable name: `repeat = 1`, `repeat(x)`.
    bool AtRepeat() const { return Check(Tok::Ident) && Peek().text == "repeat" && RepeatStartsLoop(m_toks, m_pos); }
    // The two forms become loops the VM has, as natively:
    //   repeat N { B }            is   for $hidden in 0..N { B }   (N worked out once; zero or less runs it no time)
    //   repeat { B } until (C)    is   do { B } while (!(C))       (B runs at least once)
    StmtPtr ParseRepeat() {
        const Token at = m_toks[m_pos++];   // repeat
        if (Check(Tok::LBrace)) {
            auto st = std::make_unique<DoWhileStmt>();
            st->body = ParseBlock();
            if (!Check(Tok::Ident) || Peek().text != "until")
                throw ScriptError("parse error: expected `until (condition)` after the body of `repeat { }` (or a count before "
                                  "the body: `repeat 3 { }`), got " + GotText(), Peek().line, Peek().column);
            ++m_pos;
            Expect(Tok::LParen, "'(' after `until`");
            ExprPtr cond = ParseExpression();
            Expect(Tok::RParen, "')'");
            st->cond = std::make_unique<UnaryExpr>(Tok::Not, std::move(cond));
            EndStatement();
            return st;
        }
        auto fe = std::make_unique<ForEachStmt>();
        fe->repeatCount = true;
        fe->iterable = std::make_unique<NumberExpr>(0.0);
        fe->rangeEnd = ParseExpression();
        NameRangeLocals(*fe);
        if (!Check(Tok::LBrace))
            throw ScriptError("parse error: expected '{' after the count of `repeat` (`repeat 3 { }`), got " + GotText(),
                              Peek().line, Peek().column);
        fe->body = ParseBlock();
        fe->line = at.line;
        fe->column = at.column;
        return fe;
    }
    // What `for x in ...` and `foreach (x in ...)` walk: a collection, or the whole numbers of `a..b` (b not included;
    // round E6 natively). `..` is two '.' tokens side by side; only here may a range be written.
    void ParseLoopSource(ForEachStmt& fe) {
        const bool saved = m_rangeHead;
        m_rangeHead = true;
        ExprPtr lo;
        try {
            lo = ParseExpression();
        } catch (...) {
            m_rangeHead = saved;
            throw;
        }
        m_rangeHead = saved;
        fe.iterable = std::move(lo);
        if (!IsRangeAhead()) return;
        m_pos += 2;
        if (Check(Tok::Assign))
            throw ScriptError("`..=` is for `match` patterns; a range to walk is written `a..b` (b not included): write "
                              "`a..b + 1`", Peek().line, Peek().column);
        fe.rangeEnd = ParseExpression();
        NameRangeLocals(fe);
    }
    // The hidden locals of a range loop: its next number and its end (names no script can write).
    void NameRangeLocals(ForEachStmt& fe) {
        const std::string n = std::to_string(m_rangeLoops++);
        fe.counterVar = "$next" + n;
        fe.endVar = "$end" + n;
    }
    // `..` at m_pos: two '.' side by side on one line.
    bool IsRangeAhead() const {
        return Check(Tok::Dot) && m_toks[m_pos + 1].type == Tok::Dot && m_toks[m_pos + 1].line == Peek().line &&
               m_toks[m_pos + 1].column == Peek().column + 1;
    }
    [[noreturn]] void RefuseRange(int line, int column) const {
        throw ScriptError("a range (`a..b`) is written only after `in` in a loop: `for i in a..b { }` (or use "
                          "range(from, to))", line, column);
    }

    // The end of an expression statement or a declaration. Scripts may put statements side by side without a ';'
    // (`a() b()`), so a name may follow; but a number, a string or a '{' straight after an expression on the same
    // line is no statement anyone writes: reading it as one hid mistakes (`repeat 3 { }` ran its block once).
    void EndStatement() {
        if (Match(Tok::Semicolon)) return;
        const Token& t = Peek();
        if (t.line != Prev().line) return;
        if (t.type == Tok::Number || t.type == Tok::String || t.type == Tok::LBrace)
            throw ScriptError(std::string("parse error: expected the end of the statement (a new line or ';'), got ") +
                              (t.type == Tok::Number ? "'" + t.text + "'" : std::string(TokName(t.type))), t.line, t.column);
    }

    // `[a, b] in` or `{x, y} in` (m_pos at the bracket): an unpacking loop variable.
    bool IsUnpackLoopAhead() const {
        const Tok close = Check(Tok::LBracket) ? Tok::RBracket : Tok::RBrace;
        std::size_t i = m_pos + 1;
        while (m_toks[i].type == Tok::Ident || m_toks[i].type == Tok::Comma || m_toks[i].type == Tok::Colon) ++i;
        return m_toks[i].type == close && m_toks[i + 1].type == Tok::In;
    }
    // `[a, _, c]` or `{x, y: py}`: the names to unpack into, from the opening bracket through the closing one.
    void ParseUnpackNames(DestructureStmt& st) {
        st.isMap = Check(Tok::LBrace);
        const Tok close = st.isMap ? Tok::RBrace : Tok::RBracket;
        ++m_pos;   // '[' or '{'
        while (!Check(close)) {
            std::string key = Expect(Tok::Ident, "a name to unpack into").text;
            if (key.find('.') != std::string::npos) throw ScriptError("can't unpack into '" + key + "': use a plain name", Prev().line, Prev().column);
            std::string name = key;
            if (st.isMap && Match(Tok::Colon)) name = Expect(Tok::Ident, "a name after ':'").text;   // {x: px}
            if (!st.isMap && name == "_") name.clear();
            for (auto& prev : st.names)
                if (!name.empty() && prev == name) throw ScriptError("'" + name + "' is unpacked twice", Prev().line, Prev().column);
            st.names.push_back(name);
            if (st.isMap) st.keys.push_back(key);
            if (!Match(Tok::Comma)) break;
        }
        Expect(close, st.isMap ? "'}'" : "']'");
        if (st.names.empty()) throw ScriptError("nothing to unpack", Peek().line, Peek().column);
    }
    // The rest of `for [a, b] in xs body` (or `foreach (var [a, b] in xs) body` when `paren`): a loop over a hidden
    // variable whose body starts by unpacking it (`var [a, b] = item`).
    StmtPtr ParseUnpackLoop(bool paren) {
        auto un = std::make_unique<DestructureStmt>();
        un->declare = true;
        un->line = Peek().line;
        ParseUnpackNames(*un);
        Expect(Tok::In, "'in'");
        auto fe = std::make_unique<ForEachStmt>();
        fe->var = "__item" + std::to_string(m_unpackLoops++);
        fe->iterable = ParseExpression();
        if (paren) Expect(Tok::RParen, "')'");
        un->init = std::make_unique<VarExpr>(fe->var);
        fe->body.push_back(std::move(un));
        for (auto& st : ParseBlockOrStmt()) fe->body.push_back(std::move(st));
        return fe;
    }
    // `[a, b] = ...` at the start of a statement: a bracket of plain names (or _) closed and followed by '='.
    bool IsDestructureAssignAhead() const {
        std::size_t i = m_pos + 1;
        bool sawName = false;
        while (m_toks[i].type == Tok::Ident && m_toks[i].text.find('.') == std::string::npos) {
            sawName = true;
            ++i;
            if (m_toks[i].type == Tok::Comma) { ++i; continue; }
            break;
        }
        return sawName && m_toks[i].type == Tok::RBracket && m_toks[i + 1].type == Tok::Assign;
    }
    StmtPtr ParseDestructure(bool declare) {
        auto st = std::make_unique<DestructureStmt>();
        st->declare = declare;
        ParseUnpackNames(*st);
        Expect(Tok::Assign, "'=' after the names to unpack");
        st->init = ParseExpression();
        Match(Tok::Semicolon);
        return st;
    }

    std::vector<StmtPtr> SingleStmt() {
        std::vector<StmtPtr> v;
        v.push_back(ParseStatement());
        return v;
    }

    // Expression grammar with precedence climbing.
    // The value after `=` in a declaration. `var m = {}` makes an empty map (named keys: m["hp"] = 3); a typed
    // declaration keeps `{}` as an empty list (`int[] xs = {}`, C#'s collection initializer), as everywhere else.
    ExprPtr ParseInitializer(bool untyped) {
        if (untyped && Check(Tok::LBrace) && m_toks[m_pos + 1].type == Tok::RBrace) {
            const Tok after = m_toks[m_pos + 2].type;
            if (after == Tok::Semicolon || after == Tok::End || after == Tok::RBrace || after == Tok::Comma ||
                m_toks[m_pos + 2].line != Peek().line) {
                m_pos += 2;
                return std::make_unique<MapExpr>();
            }
        }
        return ParseExpression();
    }
    // The parameters and body of `function name(...) { }` or `function (...) { }` (m_pos at the '('), as a lambda.
    ExprPtr LambdaFromFunction() {
        StmtNestGuard guard(m_stmtNesting, *this);
        FunctionDecl d = ParseParamsAndBody();
        auto lam = std::make_unique<LambdaExpr>();
        lam->id = g_nextLambda++;
        lam->params = std::move(d.params);
        lam->defaults = std::move(d.defaults);
        lam->body = std::move(d.body);
        return lam;
    }
    // `event Name;` or `[public] event Action<int> Name;`: declares an event. Its value can be called to raise it
    // (`Name(args)` runs every listener added with `Name += handler`, in the order they were added).
    bool IsEventDeclAhead() const {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && (m_toks[i].text == "public" || m_toks[i].text == "private" ||
                                                m_toks[i].text == "static")) ++i;
        if (m_toks[i].type != Tok::Ident || m_toks[i].text != "event" || m_toks[i + 1].type != Tok::Ident) return false;
        int idents = 0;
        const std::size_t end = ScanIdentRun(i + 1, idents);
        const Tok after = m_toks[end].type;
        return after == Tok::Semicolon || after == Tok::RBrace || after == Tok::End || m_toks[end].line != m_toks[i].line;
    }
    StmtPtr ParseEventDecl() {
        while (Peek().text != "event") ++m_pos;
        ++m_pos;
        const int line = Peek().line;
        const std::string name = ConsumeIdentRun("event name");
        if (name.find('.') != std::string::npos)
            throw ScriptError("an event needs a plain name, not '" + name + "'", line, Prev().column);
        Match(Tok::Semicolon);
        auto ev = std::make_unique<MapExpr>();
        ev->keys.push_back("__event");
        ev->values.push_back(std::make_unique<StringExpr>(name));
        auto st = std::make_unique<VarDeclStmt>(name, std::move(ev));
        st->line = line;
        return st;
    }
    ExprPtr ParseExpression() {
        if (m_nesting == 0) m_operators = 0;   // a new top-level expression
        return ParseAssignment();
    }

    // Ternary: cond ? a : b (lower precedence than assignment's RHS).
    ExprPtr ParseTernary() {
        ExprPtr c = ParseCoalesce();
        if (Match(Tok::Question)) {
            ExprPtr a = ParseAssignment();
            Expect(Tok::Colon, "':'");
            ExprPtr b = ParseAssignment();
            return std::make_unique<TernaryExpr>(std::move(c), std::move(a), std::move(b));
        }
        return c;
    }
    // `x =>`, `(x) =>`, `(int a, int b) =>`, `() =>` ?
    bool IsLambdaAhead() const {
        if (Check(Tok::Ident) && m_toks[m_pos + 1].type == Tok::Arrow) return true;
        if (!Check(Tok::LParen)) return false;
        int depth = 0;
        for (std::size_t i = m_pos; i < m_toks.size(); ++i) {
            if (m_toks[i].type == Tok::LParen) ++depth;
            else if (m_toks[i].type == Tok::RParen) {
                if (--depth == 0) return i + 1 < m_toks.size() && m_toks[i + 1].type == Tok::Arrow;
            }
        }
        return false;
    }
    ExprPtr ParseLambda() {
        StmtNestGuard guard(m_stmtNesting, *this);
        struct Plain { int& k; int v; ~Plain() { k = v; } } plain{m_fnKind, m_fnKind};
        m_fnKind = 1;   // a lambda is a plain function: no `await` in it (design note 73)
        auto lam = std::make_unique<LambdaExpr>();
        lam->id = g_nextLambda++;
        if (Check(Tok::Ident)) lam->params.push_back(m_toks[m_pos++].text);
        else {
            Expect(Tok::LParen, "'('");
            bool sawDefault = false;
            while (!Check(Tok::RParen)) {
                // `(long n)`, `(List<int> xs)`: kept and checked as a function's parameters are (design note 135)
                const unsigned char pk = (unsigned char)(DeclKindAhead() & 0x0F);
                const auto item = ItemKindAhead();
                std::string p = ConsumeIdentRun("parameter");
                if (pk) { lam->paramKinds.resize(lam->params.size()); lam->paramKinds.push_back(pk); }
                if (const unsigned char items = CollectionItems(item.first, item.second)) {
                    lam->paramItems.resize(lam->params.size());
                    lam->paramItems.push_back(items);
                }
                ExprPtr def;
                if (Match(Tok::Assign)) { def = ParseExpression(); sawDefault = true; }
                else if (sawDefault)
                    throw ScriptError("parameter '" + p + "' needs a default too (ones with defaults come last)", Peek().line);
                lam->params.push_back(std::move(p));
                lam->defaults.push_back(std::move(def));
                if (!Match(Tok::Comma)) break;
            }
            Expect(Tok::RParen, "')'");
        }
        Expect(Tok::Arrow, "'=>'");
        ItemScope items(m_itemVars);
        for (const std::string& p : lam->params) m_itemVars.back()[p] = {(unsigned char)KAny, false};
        if (Check(Tok::LBrace)) lam->body = ParseBlock();
        else lam->body.push_back(std::make_unique<ReturnStmt>(ParseExpression()));
        return lam;
    }
    // `<<= >>= &= |= ^=` (design note 137, as natively): the lexer makes two touching tokens of each (`<` `<=`, `>`
    // `>=`, `&` `=`, ...), as it never joins `<<` or `>>` (generic types end in `>>`). The operator, or Tok::End.
    Tok BitAssignAhead() const {
        const Token& a = m_toks[m_pos];
        if (a.type == Tok::End) return Tok::End;
        const Token& b = m_toks[m_pos + 1];
        if (b.line != a.line || b.column != a.column + 1) return Tok::End;
        if (a.type == Tok::Lt && b.type == Tok::Le) return Tok::Shl;
        if (a.type == Tok::Gt && b.type == Tok::Ge) return Tok::Shr;
        if (b.type == Tok::Assign && (a.type == Tok::BitAnd || a.type == Tok::BitOr || a.type == Tok::BitXor)) return a.type;
        return Tok::End;
    }
    // `left op= value`: a name is `left = left op value`; a list or map item is read and set once
    // (IndexCompoundAssign). Shared by `+= -= *= /= %=` and the bit assignments (design note 137).
    ExprPtr CompoundAssign(ExprPtr left, Tok bin, ExprPtr value) {
        if (auto* var = dynamic_cast<VarExpr*>(left.get())) {
            const std::string name = var->n;
            auto combined = std::make_unique<BinaryExpr>(bin, std::make_unique<VarExpr>(name), std::move(value));
            return std::make_unique<AssignExpr>(name, std::move(combined));
        }
        if (dynamic_cast<IndexExpr*>(left.get())) {
            auto* ix = static_cast<IndexExpr*>(left.release());
            auto out = std::make_unique<IndexCompoundAssignExpr>(std::move(ix->arr), std::move(ix->index), bin, std::move(value));
            delete ix;
            return out;
        }
        throw ScriptError("invalid assignment target", Peek().line, Peek().column);
    }
    ExprPtr ParseAssignment() {
        if (IsLambdaAhead()) return ParseLambda();
        ExprPtr left = ParseTernary();
        if (const Tok bop = BitAssignAhead(); bop != Tok::End) {   // x <<= n is x = x << n (design note 137)
            m_pos += 2;
            return CompoundAssign(std::move(left), bop, ParseAssignment());
        }
        if (Match(Tok::QuestionQuestionEq)) {
            if (auto* var = dynamic_cast<VarExpr*>(left.get()))
                return std::make_unique<NullishAssignExpr>(var->n, ParseAssignment());
            throw ScriptError("invalid ??=", Peek().line);
        }
        if (Match(Tok::Assign)) {
            ExprPtr value = ParseAssignment();
            if (auto* var = dynamic_cast<VarExpr*>(left.get())) {
                if (!var->dotted) value = TypedItemsInit(std::move(value), ItemsOfVar(var->n));   // design note 135
                return std::make_unique<AssignExpr>(var->n, std::move(value));
            }
            // Assigning a member of an expression: GetComponent<SpriteRenderer>().color = c.
            if (dynamic_cast<MemberExpr*>(left.get())) {
                auto* me = static_cast<MemberExpr*>(left.release());
                auto out = std::make_unique<MemberAssignExpr>(std::move(me->obj), me->name, std::move(value));
                delete me;
                return out;
            }
            // Assigning to an array element: arr[i] = value.
            if (dynamic_cast<IndexExpr*>(left.get())) {
                auto* ix = static_cast<IndexExpr*>(left.release());
                auto out = std::make_unique<IndexAssignExpr>(
                    std::move(ix->arr), std::move(ix->index), std::move(value));
                delete ix;
                return out;
            }
            throw ScriptError("invalid assignment target", Peek().line, Peek().column);
        }
        // Compound assignment: x += e  desugars to  x = x + e. Also works on an
        // element target: arr[i] += e / map["k"] += e.
        if (Check(Tok::PlusEq) || Check(Tok::MinusEq) ||
            Check(Tok::StarEq) || Check(Tok::SlashEq) || Check(Tok::PercentEq)) {
            Tok t = Peek().type; ++m_pos;
            Tok bin = t == Tok::PlusEq ? Tok::Plus : t == Tok::MinusEq ? Tok::Minus
                    : t == Tok::StarEq ? Tok::Star : t == Tok::SlashEq ? Tok::Slash : Tok::Percent;
            ExprPtr value = ParseAssignment();
            if (auto* var = dynamic_cast<VarExpr*>(left.get())) {
                std::string name = var->n;
                // += / -= on a name may subscribe a function. A number still adds.
                if (t == Tok::PlusEq || t == Tok::MinusEq)
                    return std::make_unique<EventOrCompoundExpr>(
                        name, std::move(value), t == Tok::MinusEq, bin);
            }
            return CompoundAssign(std::move(left), bin, std::move(value));
        }
        // Postfix increment/decrement: x++  ->  x = x + 1  (also x--). Works on an
        // element target too: arr[i]++ / map["k"]--.
        if (Check(Tok::Inc) || Check(Tok::Dec)) {
            Tok bin = Peek().type == Tok::Inc ? Tok::Plus : Tok::Minus; ++m_pos;
            if (auto* var = dynamic_cast<VarExpr*>(left.get())) {
                std::string name = var->n;
                auto combined = std::make_unique<BinaryExpr>(
                    bin, std::make_unique<VarExpr>(name), std::make_unique<NumberExpr>(1.0));
                // Its value is the one from before (`var j = i++` gives j the old i): the new value with the step
                // taken back. As a statement (`i++;`, a for loop's step) the compiler drops that part (postfixUndo).
                auto undo = std::make_unique<BinaryExpr>(bin == Tok::Plus ? Tok::Minus : Tok::Plus,
                                                         std::make_unique<AssignExpr>(name, std::move(combined)),
                                                         std::make_unique<NumberExpr>(1.0));
                undo->postfixUndo = true;
                return undo;
            }
            if (dynamic_cast<IndexExpr*>(left.get())) {
                auto* ix = static_cast<IndexExpr*>(left.release());
                auto out = std::make_unique<IndexCompoundAssignExpr>(
                    std::move(ix->arr), std::move(ix->index), bin, std::make_unique<NumberExpr>(1.0));
                delete ix;
                return out;
            }
            throw ScriptError("invalid increment target", Peek().line, Peek().column);
        }
        return left;
    }
    // a + b + c ... parses in a loop, but builds a tree as deep as it is long that
    // running and freeing it walk recursively: cap the operators in one expression.
    static constexpr int kMaxOperators = 1000;
    void CountOperator() {
        if (++m_operators > kMaxOperators)
            throw ScriptError("parse error: expression is too long (more than " + std::to_string(kMaxOperators) + " operators)", Peek().line, Peek().column);
    }
    // a ?? b ?? c groups to the right, below || and above ?:.
    ExprPtr ParseCoalesce() {
        ExprPtr l = ParseOr();
        if (Match(Tok::QuestionQuestion)) {
            CountOperator();
            l = std::make_unique<CoalesceExpr>(std::move(l), ParseCoalesce());
        }
        return l;
    }
    ExprPtr ParseOr() {
        auto l = ParseAnd();
        while (Match(Tok::Or)) { CountOperator(); l = std::make_unique<LogicalExpr>(Tok::Or, std::move(l), ParseAnd()); }
        return l;
    }
    ExprPtr ParseAnd() {
        auto l = ParseBitOr();
        while (Match(Tok::And)) { CountOperator(); l = std::make_unique<LogicalExpr>(Tok::And, std::move(l), ParseBitOr()); }
        return l;
    }
    ExprPtr ParseBitOr() {
        auto l = ParseBitXor();
        while (Check(Tok::BitOr) && BitAssignAhead() == Tok::End) { ++m_pos; CountOperator(); l = std::make_unique<BinaryExpr>(Tok::BitOr, std::move(l), ParseBitXor()); }
        return l;
    }
    ExprPtr ParseBitXor() {
        auto l = ParseBitAnd();
        while (Check(Tok::BitXor) && BitAssignAhead() == Tok::End) { ++m_pos; CountOperator(); l = std::make_unique<BinaryExpr>(Tok::BitXor, std::move(l), ParseBitAnd()); }
        return l;
    }
    ExprPtr ParseBitAnd() {
        auto l = ParseEquality();
        while (Check(Tok::BitAnd) && BitAssignAhead() == Tok::End) { ++m_pos; CountOperator(); l = std::make_unique<BinaryExpr>(Tok::BitAnd, std::move(l), ParseEquality()); }
        return l;
    }
    ExprPtr ParseEquality() {
        auto l = ParseComparison();
        while (Check(Tok::Eq) || Check(Tok::Ne)) { Tok op = Peek().type; ++m_pos; CountOperator(); l = std::make_unique<BinaryExpr>(op, std::move(l), ParseComparison()); }
        return l;
    }
    ExprPtr ParseComparison() {
        auto l = ParseShift();
        for (;;) {
            if ((Check(Tok::Lt) || Check(Tok::Gt) || Check(Tok::Le) || Check(Tok::Ge)) && BitAssignAhead() == Tok::End) {
                Tok op = Peek().type; ++m_pos; CountOperator();
                l = std::make_unique<BinaryExpr>(op, std::move(l), ParseShift());
                continue;
            }
            // `value is Type`: a class (or one it extends) or a kind of value (number, string, bool, list, map,
            // function, vector, null). The type word is kept as text for the machine (Tok::Is, BasicRuntime::IsType).
            if (Check(Tok::Ident) && Peek().text == "is" && m_toks[m_pos + 1].type == Tok::Ident &&
                m_toks[m_pos + 1].line == Peek().line) {
                const int line = Peek().line;
                m_pos += 1;
                std::string type = m_toks[m_pos].text, builtin;
                const std::size_t typeAt = m_pos;
                const int words = BuiltinTypeAt(m_pos, builtin);   // `is unsigned int`; `is i32` is an error
                if (words) type = builtin;
                m_pos += words ? (std::size_t)words : 1;
                m_pos = SkipTypeSuffix(m_pos);   // `is List<int>`
                CheckTypeWords(typeAt, m_pos);
                CountOperator();
                l = std::make_unique<BinaryExpr>(Tok::Is, std::move(l), std::make_unique<StringExpr>(type));
                l->line = line;
                continue;
            }
            return l;
        }
    }
    // `a << n` and `a >> n` (whole-number bit shifts). The lexer never makes one token of `<<` or `>>` (generic types
    // such as List<List<int>> end in `>>`), so two touching '<' or '>' on one line are joined here.
    bool ShiftAhead(Tok t) const {
        const Token& a = m_toks[m_pos];
        const Token& b = m_toks[m_pos + 1];
        return a.type == t && b.type == t && a.line == b.line && b.column == a.column + 1;
    }
    ExprPtr ParseShift() {
        auto l = ParseTerm();
        while (ShiftAhead(Tok::Lt) || ShiftAhead(Tok::Gt)) {
            const Tok op = Peek().type == Tok::Lt ? Tok::Shl : Tok::Shr;
            m_pos += 2; CountOperator();
            l = std::make_unique<BinaryExpr>(op, std::move(l), ParseTerm());
        }
        return l;
    }
    ExprPtr ParseTerm() {
        auto l = ParseFactor();
        while (Check(Tok::Plus) || Check(Tok::Minus)) { Tok op = Peek().type; ++m_pos; CountOperator(); l = std::make_unique<BinaryExpr>(op, std::move(l), ParseFactor()); }
        return l;
    }
    ExprPtr ParseFactor() {
        auto l = ParseAsCast();
        while (Check(Tok::Star) || Check(Tok::Slash) || Check(Tok::Percent)) { Tok op = Peek().type; ++m_pos; CountOperator(); l = std::make_unique<BinaryExpr>(op, std::move(l), ParseAsCast()); }
        return l;
    }
    ExprPtr ParseUnary() {
        // Every nested expression ('(', '-', '!', ...) comes through here: cap the
        // depth so thousands of them are a parse error, not a stack overflow.
        if (m_nesting >= 256) throw ScriptError("parse error: expression nested too deeply", Peek().line, Peek().column);
        struct NestGuard { int& n; explicit NestGuard(int& d) : n(d) { ++n; } ~NestGuard() { --n; } } guard(m_nesting);
        if (Match(Tok::Plus)) return ParseUnary();   // +x is x
        if (Check(Tok::Minus) || Check(Tok::Not) || Check(Tok::BitNot)) { Tok op = Peek().type; ++m_pos; return std::make_unique<UnaryExpr>(op, ParseUnary()); }
        if (AwaitAhead()) return ParseAwait();   // design note 73
        // Prefix ++x / --x  ->  x = x + 1 / x = x - 1.
        if (Check(Tok::Inc) || Check(Tok::Dec)) {
            Tok bin = Peek().type == Tok::Inc ? Tok::Plus : Tok::Minus; ++m_pos;
            ExprPtr target = ParseUnary();
            auto* var = dynamic_cast<VarExpr*>(target.get());
            if (!var) throw ScriptError("invalid increment target", Peek().line, Peek().column);
            std::string name = var->n;
            auto combined = std::make_unique<BinaryExpr>(
                bin, std::make_unique<VarExpr>(name), std::make_unique<NumberExpr>(1.0));
            return std::make_unique<AssignExpr>(name, std::move(combined));
        }
        return ParsePostfix();
    }
    // Postfix indexing: base[i][j]...
    // One `.name` or `.name(args)` step. `safe` skips the step when the receiver is null.
    ExprPtr ParseMemberStep(ExprPtr e, bool safe) {
        std::string path = Expect(Tok::Ident, "member name").text;
        std::vector<std::string> parts;
        for (std::size_t a = 0, b; a <= path.size(); a = b + 1) {
            b = path.find('.', a); if (b == std::string::npos) b = path.size();
            parts.push_back(path.substr(a, b - a));
        }
        for (std::size_t k = 0; k + 1 < parts.size(); ++k)
            e = std::make_unique<MemberExpr>(std::move(e), parts[k], safe);
        if (Match(Tok::LParen)) {
            auto call = std::make_unique<MethodCallExpr>(std::move(e), parts.back(), safe);
            if (!Check(Tok::RParen)) {
                do { call->args.push_back(ParseExpression()); } while (Match(Tok::Comma));
            }
            Expect(Tok::RParen, "')'");
            return call;
        }
        return std::make_unique<MemberExpr>(std::move(e), parts.back(), safe);
    }
    // `name = value, ...}` of a struct literal or a `with` (m_pos after the `{`), to the closing `}`: each name goes to
    // `names` (or, with `asText`, into `values` as text before its value).
    void ParseFieldValues(std::vector<ExprPtr>& values, std::vector<std::string>& names, bool* asText) {
        while (!Check(Tok::RBrace)) {
            const Token f = Expect(Tok::Ident, "a field name");
            if (f.text.find('.') != std::string::npos)
                throw ScriptError("parse error: expected a field name, got '" + f.text + "'", f.line, f.column);
            Expect(Tok::Assign, "'=' after the field name");
            if (asText) values.push_back(std::make_unique<StringExpr>(f.text));
            else names.push_back(f.text);
            values.push_back(ParseExpression());
            if (!Match(Tok::Comma)) break;
        }
        Expect(Tok::RBrace, "'}'");
    }
    // `value as T` (the native compiler's conversion, between unary and * / %: `-1 as unsigned long` converts -1): T a
    // number type, char, bool or string; the same node as `(T)x`.
    ExprPtr ParseAsCast() {
        ExprPtr e = ParseUnary();
        while (Check(Tok::Ident) && Peek().text == "as" && Peek().line == Prev().line) {
            std::string type;
            const int n = BuiltinTypeAt(m_pos + 1, type);
            if (!n || type == "void" || type == "string_view") break;
            m_pos += 1 + (std::size_t)n;
            e = std::make_unique<CastExpr>(type, std::move(e));
        }
        return e;
    }
    ExprPtr ParsePostfix() {
        ExprPtr e = ParsePrimary();
        // After `?.`, the rest of this chain is skipped when a step is null.
        bool safe = false;
        for (;;) {
            // `[a, b] = ...` on a new line starts a statement (destructuring), it does not index the line before
            if (Check(Tok::LBracket) && Peek().line != Prev().line && IsDestructureAssignAhead()) break;
            if (Check(Tok::Ident) && Peek().text == "with" && Peek().line == Prev().line &&
                m_toks[m_pos + 1].type == Tok::LBrace && m_toks[m_pos + 1].line == Peek().line) {
                // `v with { y = 0 }` (design note 127, as natively): a copy of the object v with those fields changed,
                // the method call v.__with("y", 0) (BasicRuntime::WithFields)
                const Token w = m_toks[m_pos];
                m_pos += 2;
                auto call = std::make_unique<MethodCallExpr>(std::move(e), "__with");
                std::vector<std::string> unused;
                bool asText = true;
                ParseFieldValues(call->args, unused, &asText);
                if (call->args.empty()) throw ScriptError("parse error: `with { }` needs at least one field to change", w.line, w.column);
                e = std::move(call);
            } else if (Match(Tok::LBracket)) {
                ExprPtr idx = ParseExpression();
                Expect(Tok::RBracket, "']'");
                e = std::make_unique<IndexExpr>(std::move(e), std::move(idx), safe);
            } else if (Check(Tok::LParen) && Peek().line == Prev().line) {
                // f(1)(2), fs[0](x): call the value the expression gives (a lambda or a function value)
                ++m_pos;
                auto call = std::make_unique<MethodCallExpr>(std::move(e), "Invoke", safe);
                call->line = Prev().line;
                if (!Check(Tok::RParen)) {
                    do { call->args.push_back(ParseExpression()); } while (Match(Tok::Comma));
                }
                Expect(Tok::RParen, "')'");
                e = std::move(call);
            } else if (Match(Tok::QuestionDot)) {
                safe = true;
                e = ParseMemberStep(std::move(e), true);
            } else if (IsRangeAhead()) {   // `a..b`: the loop that reads it takes it from here (ParseLoopSource)
                if (!m_rangeHead) RefuseRange(Peek().line, Peek().column);
                break;
            } else if (Match(Tok::Dot)) {
                e = ParseMemberStep(std::move(e), safe);
            } else break;
        }
        return e;
    }
    // `{ a, b, c }` — a C# collection / array initializer (nested for dictionaries).
    ExprPtr ParseBraceList() {
        Expect(Tok::LBrace, "'{'");
        // {"key": value, name: value}: a map literal
        if ((Check(Tok::String) || (Check(Tok::Ident) && Peek().text.find('.') == std::string::npos)) &&
            m_toks[m_pos + 1].type == Tok::Colon) {
            auto map = std::make_unique<MapExpr>();
            while (!Check(Tok::RBrace) && !Check(Tok::End)) {
                if (!Check(Tok::String) && !Check(Tok::Ident)) throw ScriptError("parse error: expected a key (a name or text) in the map", Peek().line, Peek().column);
                std::string key = m_toks[m_pos++].text;
                Expect(Tok::Colon, "':' after the key");
                for (auto& k : map->keys) if (k == key) throw ScriptError("the key '" + key + "' is in this map twice", Prev().line, Prev().column);
                map->keys.push_back(std::move(key));
                map->values.push_back(ParseExpression());
                if (!Match(Tok::Comma)) break;
            }
            Expect(Tok::RBrace, "'}'");
            return map;
        }
        auto arr = std::make_unique<ArrayExpr>();
        while (!Check(Tok::RBrace) && !Check(Tok::End)) {
            arr->elems.push_back(ParseExpression());
            if (!Match(Tok::Comma)) break;
        }
        Expect(Tok::RBrace, "'}'");
        return arr;
    }
    // After `new`: arrays, lists, dictionaries, or a constructor call (new Vector3(...)).
    ExprPtr ParseNew() {
        if (Check(Tok::LBracket)) {                        // new[] { 1, 2, 3 }
            m_pos = SkipTypeSuffix(m_pos);
            return Check(Tok::LBrace) ? ParseBraceList() : std::make_unique<ArrayExpr>();
        }
        const std::size_t typeTok = m_pos;
        std::string type = Expect(Tok::Ident, "type after 'new'").text;
        {
            std::string builtin;   // `new unsigned char[4]`; `new uint[4]` is an error
            if (BuiltinTypeAt(typeTok, builtin) == 2) { ++m_pos; type = builtin; }
        }
        const auto dotp = type.rfind('.');
        const std::string base = dotp == std::string::npos ? type : type.substr(dotp + 1);
        if (Check(Tok::Lt)) m_pos = SkipTypeSuffix(m_pos);   // generic arguments
        CheckTypeWords(typeTok, m_pos);   // `new List<i32>()` is an error
        if (Match(Tok::LBracket)) {                         // new int[n] / new int[] { ... }
            ExprPtr size;
            if (!Check(Tok::RBracket)) size = ParseExpression();
            while (Match(Tok::Comma)) ParseExpression();
            Expect(Tok::RBracket, "']'");
            if (Check(Tok::LBrace)) return ParseBraceList();
            auto call = std::make_unique<CallExpr>("__new_array");
            if (size) call->args.push_back(std::move(size));
            return call;
        }
        static const std::set<std::string> kLists = {"List", "HashSet", "Queue", "Stack", "LinkedList", "ArrayList", "SortedSet"};
        static const std::set<std::string> kMaps  = {"Dictionary", "SortedDictionary", "Hashtable", "SortedList"};
        if (kLists.count(base) || kMaps.count(base)) {
            ExprPtr from;                                    // new List<int>(other) copies
            if (Match(Tok::LParen)) {
                if (!Check(Tok::RParen)) from = ParseExpression();
                while (Match(Tok::Comma)) ParseExpression();
                Expect(Tok::RParen, "')'");
            }
            ExprPtr init = Check(Tok::LBrace) ? ParseBraceList() : nullptr;
            auto call = std::make_unique<CallExpr>(kMaps.count(base) ? "__new_map" : "__new_list");
            if (init) call->args.push_back(std::move(init));
            else if (from) call->args.push_back(std::move(from));
            return call;
        }
        if (m_userClasses.count(base)) {                 // new Item("Potion") / new Item()
            auto made = std::make_unique<NewExpr>(base);
            if (Match(Tok::LParen)) {
                ParseCallArguments(made->args, made->argNames);  // `new P(h: 3)`: named, as in any call (design note 75)
                Expect(Tok::RParen, "')'");
            }
            return made;
        }
        if (m_pos == typeTok + 1) { m_pos = typeTok; return ParsePrimary(); }   // new Vector3(1, 2, 3)
        // Some other generic type: build a call named after it.
        auto call = std::make_unique<CallExpr>(type);
        if (Match(Tok::LParen)) {
            if (!Check(Tok::RParen)) { do { call->args.push_back(ParseExpression()); } while (Match(Tok::Comma)); }
            Expect(Tok::RParen, "')'");
        }
        return call;
    }
    // Split an interpolated-string template into literal + {expression} parts,
    // compiling each embedded expression with a sub-parser. `{{`/`}}` are literals.
    ExprPtr BuildInterp(const std::string& tpl) {
        auto node = std::make_unique<InterpStringExpr>();
        for (InterpPiece& piece : SplitInterpolation(tpl, false)) {
            if (!piece.hole) {
                node->AddLiteral(piece.text);
                continue;
            }
            Lexer lx(piece.text);
            std::vector<Token> sub = lx.Scan();
            for (Token& tk : sub) tk.line += Prev().line - 1;   // lines inside {} count from the string's line
            ParserImpl p(std::move(sub));
            ExprPtr value = p.ParseExpression();
            // `{hp:.2f}`, `{name:>8}`: a format spec after the ':', as format() takes
            if (!piece.marks.empty()) {
                auto call = std::make_unique<MethodCallExpr>(std::make_unique<StringExpr>("{0:" + piece.marks + "}"), "format");
                call->line = Prev().line;
                call->args.push_back(std::move(value));
                value = std::move(call);
            }
            node->AddExpr(std::move(value));
        }
        return node;
    }

    // `Heal(5)` or `Heal(bonus: 4, hp: 1)`. A name is a bare identifier followed by ':'.
    void ParseCallArguments(std::vector<ExprPtr>& args, std::vector<std::string>& names) {
        if (Check(Tok::RParen)) return;
        do {
            std::string nm;
            if (Check(Tok::Ident) && m_pos + 1 < m_toks.size() && m_toks[m_pos + 1].type == Tok::Colon) {
                nm = m_toks[m_pos].text;
                m_pos += 2;
            }
            names.push_back(std::move(nm));
            args.push_back(ParseExpression());
        } while (Match(Tok::Comma));
    }

    ExprPtr ParsePrimary() {
        if (Match(Tok::Number)) {
            // The shared lexer read the number (decimal, exponent, hex, binary) and refused a malformed one. `0..3` is
            // the number 0 and two dots: a range, which script files do not have yet.
            const Token& num = Prev();
            if (IsRangeAhead() && !m_rangeHead) RefuseRange(num.line, num.column);
            auto n = std::make_unique<NumberExpr>(Prev().number);
            n->isWhole = false;
            if (!num.isFloat && !num.suffix) {   // a whole number: its text is decimal digits (the lexer's rule)
                n->isWhole = true;
                errno = 0;
                n->whole = (std::uint64_t)std::strtoull(num.text.c_str(), nullptr, 10);
                n->wholeFits = errno != ERANGE;
            }
            if (Prev().isLong) {
                errno = 0;
                const long long iv = std::strtoll(Prev().text.c_str(), nullptr, 10);
                if (errno == ERANGE) throw ScriptError("whole number " + Prev().text + "L is too large (64 bits)", Prev().line, Prev().column);
                n->isInt = true;
                n->iv = (std::int64_t)iv;
            }
            return n;
        }
        if (Match(Tok::String)) return std::make_unique<StringExpr>(Prev().text);
        // A character literal: the lexer read it (one character, its code point and UTF-8 bytes). The script VM keeps
        // it as text of that one character.
        if (Match(Tok::Char)) {
            auto c = std::make_unique<StringExpr>(Prev().text);
            c->isChar = true;
            c->codePoint = (std::uint32_t)Prev().number;
            return c;
        }
        // `function (a, b) { ... }` as a value: the same as the lambda `(a, b) => { ... }`.
        if (Check(Tok::Function) && m_toks[m_pos + 1].type == Tok::LParen) {
            ++m_pos;
            return LambdaFromFunction();
        }
        if (Match(Tok::InterpString)) return BuildInterp(Prev().text);
        if (Match(Tok::True))   return std::make_unique<BoolExpr>(true);
        if (Match(Tok::False))  return std::make_unique<BoolExpr>(false);
        // A cast: (int)x, (float)a / b, (string)v, (unsigned char)n. An old type name in a cast is an error.
        if (Check(Tok::LParen) && m_toks[m_pos + 1].type == Tok::Ident) {
            static const std::set<std::string> kCastTypes = {
                "int", "long", "short", "float", "double", "string", "string_view", "bool", "char", "signed char",
                "unsigned char", "unsigned short", "unsigned int", "unsigned long"};
            const std::size_t w1 = m_pos + 1;
            const bool two = m_toks[w1 + 1].type == Tok::Ident && m_toks[w1 + 2].type == Tok::RParen;
            const std::size_t close = two ? w1 + 2 : w1 + 1;
            const Tok after = m_toks[close + 1].type;
            const bool operand = after == Tok::Ident || after == Tok::Number || after == Tok::LParen ||
                                 after == Tok::String || after == Tok::Char || after == Tok::Minus || after == Tok::Not;
            if (m_toks[close].type == Tok::RParen && operand) {
                const std::string& ty = m_toks[w1].text;
                if (two || kCastTypes.count(ty) || RemovedTypeWord(ty) || ty == "signed" || ty == "unsigned") {
                    std::string name;
                    if (BuiltinTypeAt(w1, name) == (two ? 2 : 1) && kCastTypes.count(name)) {
                        m_pos = close + 1;
                        return std::make_unique<CastExpr>(name, ParseUnary());
                    }
                }
                if (!two && m_enums.count(ty)) { m_pos = close + 1; return ParseUnary(); }   // (State)2
            }
        }
        if (Match(Tok::LParen)) { auto e = ParseExpression(); Expect(Tok::RParen, "')'"); return e; }
        if (Check(Tok::LBrace)) return ParseBraceList();   // int[] a = { 1, 2, 3 };
        if (Match(Tok::LBracket)) { // array literal [a, b, c]
            auto arr = std::make_unique<ArrayExpr>();
            if (!Check(Tok::RBracket)) {
                do { arr->elems.push_back(ParseExpression()); } while (Match(Tok::Comma));
            }
            Expect(Tok::RBracket, "']'");
            return arr;
        }
        if (Check(Tok::Ident)) {
            const int nameLine = Peek().line, nameCol = Peek().column;
            std::string name = m_toks[m_pos++].text;
            // C#-style `new Vector3(...)`, `new List<int>()`, `new int[] { 1, 2 }`.
            if (name == "new") return ParseNew();
            // `List<int>()`, `Map<string, int>()`: a new empty list or map without `new`, as natively (design note 126)
            if ((name == "List" || name == "Map" || name == "Set") && Check(Tok::Lt)) {
                const std::size_t after = SkipTypeSuffix(m_pos);
                if (after != m_pos && m_toks[after].type == Tok::LParen && m_toks[after + 1].type == Tok::RParen) {
                    CheckTypeWords(m_pos - 1, after);
                    if (name == "Set") {   // the prelude's Set<T>: the library's (StdlibModules.cpp, U-16)
                        m_pos = after + 2;
                        auto call = std::make_unique<CallExpr>("okay.collections.Set");
                        call->line = nameLine;
                        return call;
                    }
                    const auto item = ItemKindAt(m_pos - 1);   // the new list keeps its item type (design note 131)
                    m_pos = after + 2;
                    auto call = std::make_unique<CallExpr>(name == "Map" ? "__new_map" : "__new_list");
                    call->line = nameLine;
                    return TypedItemsInit(std::move(call), item);
                }
            }
            // Generic call `GetComponent<Type>(args)` — pass the type name as the
            // first argument so builtins can dispatch on it. (Bounds-checked: the
            // token stream has a single End sentinel, so peeking +3 can run off.)
            if (Check(Tok::Lt) && m_pos + 3 < m_toks.size() &&
                m_toks[m_pos + 1].type == Tok::Ident &&
                m_toks[m_pos + 2].type == Tok::Gt && m_toks[m_pos + 3].type == Tok::LParen) {
                std::string typeName = m_toks[m_pos + 1].text;
                m_pos += 4;   // consume  < Type > (
                auto call = std::make_unique<CallExpr>(name); call->line = Peek().line;
                call->args.push_back(std::make_unique<StringExpr>(typeName));
                if (!Check(Tok::RParen)) {
                    do { call->args.push_back(ParseExpression()); } while (Match(Tok::Comma));
                }
                Expect(Tok::RParen, "')'");
                return call;
            }
            // `P { x = 1, y = 2 }`: a struct literal, as natively (owner point 4, design note 127): the fields by name and
            // no constructor run. A `new` of P whose names start with the mark "{" (BasicRuntime::MakeInstance).
            if (Check(Tok::LBrace) && Peek().line == nameLine && m_userClasses.count(name)) {
                ++m_pos;
                auto made = std::make_unique<NewExpr>(name);
                made->args.push_back(std::make_unique<NumberExpr>(0.0));
                made->argNames.push_back("{");
                ParseFieldValues(made->args, made->argNames, nullptr);
                return made;
            }
            // `P(3)`, `P(y: 4)`: a class of this file made without `new`, as natively (owner point 4, design note 125)
            if (Check(Tok::LParen) && m_userClasses.count(name)) {
                ++m_pos;
                auto made = std::make_unique<NewExpr>(name);
                ParseCallArguments(made->args, made->argNames);
                Expect(Tok::RParen, "')'");
                return made;
            }
            if (Match(Tok::LParen)) {
                auto call = std::make_unique<CallExpr>(name); call->line = Peek().line;
                ParseCallArguments(call->args, call->argNames);
                Expect(Tok::RParen, "')'");
                // start_routine(blink(0.2)) names the routine instead of calling it now.
                // Named arguments inside it (`blink(delay: 0.2)`) travel with the values.
                if ((name == "start_routine" || name == "stop_routine") && call->args.size() == 1)
                    if (auto* inner = dynamic_cast<CallExpr*>(call->args[0].get())) {
                        auto co = std::make_unique<CallExpr>(name); co->line = call->line;
                        co->args.push_back(std::make_unique<StringExpr>(inner->name));
                        co->argNames.push_back("");
                        for (std::size_t i = 0; i < inner->args.size(); ++i) {
                            co->args.push_back(std::move(inner->args[i]));
                            co->argNames.push_back(i < inner->argNames.size() ? inner->argNames[i] : "");
                        }
                        return co;
                    }
                return call;
            }
            if (auto it = m_enumValues.find(name); it != m_enumValues.end())
                return std::make_unique<NumberExpr>(it->second);   // State.Run -> 1
            auto var = std::make_unique<VarExpr>(name);
            var->line = nameLine;
            var->column = nameCol;
            return var;
        }
        throw ScriptError("parse error: unexpected " + GotText(), Peek().line, Peek().column);
    }

    std::vector<Token> m_toks;
    std::size_t m_pos = 0;
    int m_nesting = 0;                                      // ParseUnary recursion depth
    int m_fnKind = 0;          // the body being read: 0 the top level, 1 a function or lambda, 2 an async function
    bool m_asyncNext = false;  // the next ParseParamsAndBody reads an async function's body
    // design note 135: the list or map item type each variable was declared with (`List<int> xs = ..`, `var xs =
    // List<int>()`), innermost function last, so `xs = value` later converts and checks the new value too. A name
    // declared without one is kept with {KAny, false} to hide an outer one.
    std::vector<std::unordered_map<std::string, std::pair<unsigned char, bool>>> m_itemVars{1};
    void NoteItems(const std::string& name, std::pair<unsigned char, bool> item, const Expr* init) {
        if (item.first == KAny && !item.second && init)
            if (auto* call = dynamic_cast<const CallExpr*>(init); call && call->name == "__typed_items" && call->args.size() == 3)
                if (auto* k = dynamic_cast<const NumberExpr*>(call->args[1].get()))
                    if (auto* m = dynamic_cast<const BoolExpr*>(call->args[2].get())) item = {(unsigned char)k->v, m->v};
        m_itemVars.back()[name] = item;
    }
    std::pair<unsigned char, bool> ItemsOfVar(const std::string& name) const {
        for (auto it = m_itemVars.rbegin(); it != m_itemVars.rend(); ++it) {
            auto f = it->find(name);
            if (f != it->end()) return f->second;
        }
        return {(unsigned char)KAny, false};
    }
    struct ItemScope {
        std::vector<std::unordered_map<std::string, std::pair<unsigned char, bool>>>& s;
        explicit ItemScope(std::vector<std::unordered_map<std::string, std::pair<unsigned char, bool>>>& v) : s(v) { s.emplace_back(); }
        ~ItemScope() { s.pop_back(); }
    };
    int m_stmtNesting = 0;                                  // statement / block / lambda recursion depth
    int m_unpackLoops = 0;                                  // hidden variables of `for [a, b] in xs` loops
    int m_rangeLoops = 0;                                   // hidden variables of `for i in a..b` and `repeat n`
    bool m_rangeHead = false;                               // reading what a loop walks: `a..b` may follow
    int m_operators = 0;                                    // binary operators in this expression
    std::set<std::string> m_enums;                          // enum type names
    std::set<std::string> m_userClasses;                    // plain classes (no base), from the prepass
    std::unordered_map<std::string, UserClass> m_classes;
    std::vector<Diagnostic> m_semantic;               // type mistakes found while parsing
    std::unordered_map<std::string, double> m_enumValues;   // "State.Run" -> 1
    std::unique_ptr<ScriptError> m_aliasError;              // a type alias's mistake, thrown when the program is parsed
};


Parser::Parser(std::vector<Token> toks) : m_impl(std::make_unique<ParserImpl>(std::move(toks))) {}
Parser::~Parser() = default;
void Parser::ParseProgram(Program& out) {
    std::vector<StmtPtr> top = m_impl->ParseProgram(out.functions);
    for (auto& s : top) out.top.push_back(std::move(s));
    for (auto& kv : m_impl->TakeClasses()) out.classes[kv.first] = std::move(kv.second);
    CollectLocalNames(out);
}
std::vector<Diagnostic> Parser::ParseProgramRecovering() { return m_impl->ParseProgramRecovering(); }
ExprPtr Parser::ParseExpression() { return m_impl->ParseExpression(); }
bool Parser::AtEnd() const { return m_impl->AtEnd(); }

void ParseSource(const std::string& source, Program& out) {
    std::vector<Token> toks;
    try {
        Lexer lx(source);
        toks = lx.Scan();
    } catch (const ScriptError& e) {
        throw SyntaxError(e);
    } catch (const std::exception& e) {   // a number too large for a double
        throw SyntaxError(std::string("bad number: ") + e.what(), 0);
    }
    Parser p(std::move(toks));
    try {
        p.ParseProgram(out);
    } catch (const SyntaxError&) {
        throw;
    } catch (const ScriptError& e) {
        throw SyntaxError(e);
    }
}

std::vector<Diagnostic> ValidateSource(const std::string& source) {
    std::vector<Token> toks;
    try {
        Lexer lx(source);
        toks = lx.Scan();
    } catch (const ScriptError& e) {
        return {Diagnostic{e.line, e.what(), 0, e.column}};
    } catch (const std::exception& e) {
        return {Diagnostic{0, std::string("bad number: ") + e.what(), 0, 0}};
    }
    Parser p(std::move(toks));
    return p.ParseProgramRecovering();
}

} // namespace okayscript
