// The module-file parser (ModuleParser.hpp). Recursive descent over the tokens of OkayScript's lexer, one function per
// precedence level (C-family operator order, as today's OkayScript). Written for this project from the grammar in the
// design note; no other parser's code.
//
// Statements end at a newline or ';'. An expression goes on over a line break only inside ( ) [ ] { }, or when the
// next line starts with a binary operator other than '*' (a line starting with '*', '(', '[', '++' or '--' starts a
// new statement: `*p = 1`).
// dup-allow: the module grammar waits outside okayscript/src/Parser.cpp until PR #1517 merges (design note 6.1)
#include "ModuleParser.hpp"

#include "Diag.hpp"
#include "okayscript/Lexer.hpp"  // the one lexer, and ReadEscape (one reading of escapes)
#include "okayscript/detail/Text.hpp"  // Utf8Encode
#include "okayscript/TypeNames.hpp"  // the messages for the old declaration forms (shared with the script VM)

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace okayscript {
namespace native {
void MergeTypeWords(std::vector<Token>& toks);

namespace {

using ExprP = std::unique_ptr<Expr>;
using StmtP = std::unique_ptr<Stmt>;

// Words of a later stage, refused with OS2011 where a statement or an item starts (`async` and `await` came in with
// design note 73; none are left for now).
const char* LaterStage(const std::string& word) {
    (void)word;
    return nullptr;
}

std::vector<Token> Lex(const std::string& source);

class Parser {
public:
    Parser(const std::vector<Token>& toks, const BuildConstants& build) : t_(toks), build_(build) {
        // Struct names, so `Name {` can be read as a struct literal; struct and enum names, so `Name<` can be read as
        // the start of a type.
        for (std::size_t i = 0; i + 1 < t_.size(); ++i)
            if (t_[i].type == Tok::Ident &&
                (t_[i].text == "struct" || t_[i].text == "class" || t_[i].text == "enum" || t_[i].text == "interface") &&
                t_[i + 1].type == Tok::Ident) {
                if (t_[i].text == "struct" || t_[i].text == "class") structs_.insert(t_[i + 1].text);
                types_.insert(t_[i + 1].text);
            }
        // a type alias (design note 116.3) may name a struct or a generic type: `Point { .. }`, `Many<int>` through it
        for (std::size_t i = 0; i + 2 < t_.size(); ++i)
            if (t_[i].type == Tok::Ident && t_[i].text == "type" && t_[i + 1].type == Tok::Ident &&
                t_[i + 1].line == t_[i].line && (t_[i + 2].type == Tok::Assign || t_[i + 2].type == Tok::Lt)) {
                structs_.insert(t_[i + 1].text);
                types_.insert(t_[i + 1].text);
            }
        for (const char* w : {"List", "Map", "Box", "string", "Optional"}) types_.insert(w);  // the standard library's (okay.core)
        // `dynamic` (design note 62): okay.dynamic's type, loaded only for programs that write the word
        types_.insert("dynamic");
        for (const Token& tk : t_)
            if (tk.type == Tok::Ident && tk.text == "dynamic") usesDynamic_ = true;
    }

    ModuleFile File(const std::string& path, FileRole role, const std::string& importedAs) {
        ModuleFile m;
        file_ = &m;
        role_ = role;
        ScanBuildFlags();
        m.path = path;
        m.usesDynamic = usesDynamic_;
        const Token& first = Peek();
        m.line = first.line;
        m.col = first.column;
        if (!(first.type == Tok::Ident && first.text == "module" && Peek(1).type == Tok::Ident &&
              Peek(1).line == first.line)) {
            if (role == FileRole::Import)
                Fail("OS1003", first.line, first.column,
                     "an imported file starts with `module <name>` (this file is imported as `" + importedAs +
                         "`); a file without `module` is a program and cannot be imported");
            if (role != FileRole::Program) Fail("OS1003", first.line, first.column, "a module file starts with `module name`");
            m.isProgram = true;  // design note 65: a program file
        } else {
            Next();
            if (IsOldLibraryName(Peek().text)) Fail("OS2102", Peek().line, Peek().column, OldLibraryMessage(Peek().text, "module"));
            m.name = Next().text;
            EndOfStatement();
        }
        while (IsWord("import")) {
            ImportDecl im;
            im.line = Peek().line;
            im.col = Peek().column;
            Next();
            if (Peek().type == Tok::String)
                Fail("OS2011", Peek().line, Peek().column, "import a module by its name (`import util.text`), not by a file path");
            if (Is(Tok::Ident) && IsOldLibraryName(Peek().text))  // owner, 2026-12-05: the library is okay.*, not std.*
                Fail("OS2102", Peek().line, Peek().column, OldLibraryMessage(Peek().text));
            im.path = ExpectIdent("a module name");
            if (IsWord("as") && !AtLineStart()) {
                Next();
                im.alias = ExpectPlainIdent("a name after `as`");
            }
            EndOfStatement();
            m.imports.push_back(std::move(im));
        }
        if (!m.isProgram) {
            while (Peek().type != Tok::End) Recovering([&] { TopItem(m); }, false);
            ThrowFirst();
            if (role == FileRole::Program) UnusedBuildFlags();
            return m;
        }
        m.name = ProgramName(path, m.imports);
        std::vector<StmtP> body;
        while (Peek().type != Tok::End) Recovering([&] { TopLevel(m, body); }, true);
        ThrowFirst();
        UnusedBuildFlags();
        GeneratedMain(m, body);
        return m;
    }

    // ---- Several mistakes per run (design note 117). With a list to fill (SetErrors), a mistake in one top-level
    // declaration (or top-level statement of a program file) is kept, and reading goes on at the next one: the next
    // token in the first column that starts a declaration (in a program file: any token there that does not close
    // something). The file's first mistake is still thrown at the end, with the later ones in the list.
    void SetErrors(std::vector<CompileError>* errors) { errors_ = errors; }
    template <class Fn>
    void Recovering(Fn read, bool program) {
        if (!errors_) {
            read();
            return;
        }
        const std::size_t start = pos_;
        const int bodyErrors = bodyErrors_;
        try {
            read();
            spill_ = bodyErrors_ > bodyErrors || (spill_ && t_[start].column != 1);
            return;
        } catch (const CompileError& thrown) {
            CompileError e = thrown;
            KeywordHint(e, start, program ? 2 : 1);
            // Not told, as they follow from an earlier mistake: a mistake of a declaration whose body already told one
            // (StatementRecovering: a '}' it lost, a block closed too early); a declaration that does not start in the
            // first column, or starts with '}', right after one whose body told a mistake (the rest of that body); a
            // second mistake on the line of the last one.
            if (bodyErrors_ > bodyErrors || (spill_ && (t_[start].column != 1 || t_[start].type == Tok::RBrace)) ||
                (first_ && e.line == lastLine_)) {
            } else if (!first_) {
                first_ = std::make_unique<CompileError>(e);
                lastLine_ = e.line;
            } else if (static_cast<int>(errors_->size()) < kMaxErrorsKept) {
                errors_->push_back(e);
                lastLine_ = e.line;
            }
            spill_ = bodyErrors_ > bodyErrors || (spill_ && t_[start].column != 1);
        }
        depth_ = 0;
        noStructAt_ = -1;
        refusedLit_ = false;
        nest_ = 0;
        pending_.clear();
        typeScope_.clear();
        constScope_.clear();
        inArm_ = doBody_ = awaitOperand_ = noLambda_ = false;
        if (pos_ <= start) pos_ = start + 1;
        if (pos_ > t_.size() - 1) pos_ = t_.size() - 1;
        while (Peek().type != Tok::End) {
            if (Peek().column == 1) {
                if (AtDeclaration() || AtWhen()) break;
                if (program && !Is(Tok::RBrace) && !Is(Tok::RParen) && !Is(Tok::RBracket) && !Is(Tok::Else) &&
                    !IsWord("catch") && !IsWord("case") && !IsWord("default"))
                    break;
            }
            ++pos_;
        }
    }
    // Inside a block (2026-12-12, step 13): a mistake in one statement is kept like a declaration's, and reading goes on
    // at the next statement. The next statement is the first token after the mistake's line that starts a line, is
    // indented no deeper than the failed statement, is outside any brackets the failed statement opened, and does not
    // go on with it (`else`, `catch`, `finally`, `.Method()`, `&&`, `||`, `=>`); or the '}' that closes this block (one
    // indented less than the statement: a '}' at the statement's own depth closes a block the statement opened, its
    // '{' lost). A mistake in a statement that starts in the first column, or a first-column word met while skipping,
    // is taken as a missing '}' before a declaration: it is left to the declaration around it (Recovering), so it is
    // told once, and not at all when this declaration already told a mistake (it would only follow from that one).
    void StatementRecovering(Stmt& block) {
        const std::size_t start = pos_;
        const int depth = depth_, noStruct = noStructAt_, nest = nest_;
        const bool arm = inArm_, doBody = doBody_, awaitOp = awaitOperand_, noLambda = noLambda_, refused = refusedLit_;
        const std::size_t types = typeScope_.size(), consts = constScope_.size();
        try {
            block.body.push_back(Statement());
            return;
        } catch (CompileError& e) {
            KeywordHint(e, start, 0);
            const Token& first = t_[start];
            if (Is(Tok::End) || static_cast<int>(errors_->size()) >= kMaxErrorsKept || first.column == 1) throw;
            // the block's indentation: its first statement's column (a stray token before a statement moves the statement's)
            int indent = first.column;
            if (!block.body.empty() && block.body.front() && block.body.front()->col > 0 &&
                block.body.front()->line < first.line)
                indent = block.body.front()->col;
            int braces = 0, brackets = 0;
            std::size_t k = start;
            for (; k + 1 < t_.size(); ++k) {
                const Token& tk = t_[k];
                if (tk.type == Tok::End) throw;  // the rest of the file is inside the failed statement
                const bool lineStart = k > start && t_[k - 1].line < tk.line;
                if (lineStart && tk.column == 1 && tk.type != Tok::RBrace) throw;
                if (lineStart && braces == 0 && brackets <= 0 && tk.line > e.line && tk.column <= indent &&
                    tk.type != Tok::RBrace && tk.type != Tok::Else && tk.type != Tok::Dot && tk.type != Tok::And &&
                    tk.type != Tok::Or && tk.type != Tok::Arrow &&
                    !(tk.type == Tok::Ident && (tk.text == "catch" || tk.text == "finally" || tk.text[0] == '.')))
                    break;
                // a '{' in the middle of a line that no '}' on that line closes, or a '}' in the middle of a line that
                // more of the statement follows, is a stray one (`good +{= 1`): it opens and closes nothing
                if (tk.type == Tok::LBrace && (LastOnLine(k) || ClosedOnLine(k))) ++braces;
                if (tk.type == Tok::LBrace && LastOnLine(k)) brackets = 0;  // a block opens: `if (a > 1 {` left its '(' open
                if (tk.type == Tok::RBrace) {
                    if (braces > 0) {
                        --braces;
                    } else if (k > start && (lineStart ? tk.column < indent : EndsBlockHere(k))) {
                        break;  // the '}' of this block (`{ return 1 }` on one line)
                    }
                }
                if (tk.type == Tok::LParen || tk.type == Tok::LBracket) ++brackets;
                if (tk.type == Tok::RParen || tk.type == Tok::RBracket) --brackets;
            }
            // a second mistake on the line of the last one follows from it
            if (!first_) first_ = std::make_unique<CompileError>(e);
            else if (e.line != lastLine_) errors_->push_back(e);
            lastLine_ = e.line;
            ++bodyErrors_;
            pos_ = k;
        }
        depth_ = depth;
        noStructAt_ = noStruct;
        nest_ = nest;
        inArm_ = arm;
        doBody_ = doBody;
        awaitOperand_ = awaitOp;
        noLambda_ = noLambda;
        refusedLit_ = refused;
        pending_.clear();
        if (typeScope_.size() > types) typeScope_.resize(types);
        if (constScope_.size() > consts) constScope_.resize(consts);
    }
    // "Did you mean" for a misspelt keyword (step 13): the statement or declaration that failed starts with a word that
    // is not a keyword but is clearly close to one (`retrun 1`, `whiel (..)`, `strcut P`), and the mistake is on that
    // word's line. `kind`: 0 a statement, 1 a module file's declaration, 2 a program file's top level (either).
    void KeywordHint(CompileError& e, std::size_t start, int kind) const {
        if (!e.note.empty() || start >= t_.size()) return;
        const Token& w = t_[start];
        if (w.type != Tok::Ident || w.text.find('.') != std::string::npos || w.line != e.line) return;
        static const std::vector<std::string> statements = {
            "return", "while", "for", "foreach", "if", "else", "switch", "match", "break", "continue", "var", "const",
            "throw", "try", "defer", "repeat", "unsafe", "do", "when", "emit", "await", "spawn"};
        static const std::vector<std::string> declarations = {
            "function", "struct", "class", "enum", "interface", "extend", "const", "import", "public", "internal",
            "private", "async", "unsafe", "extern", "export", "type", "attribute", "threadlocal", "shareable", "module"};
        std::vector<std::string> words;
        if (kind != 1) words = statements;
        if (kind != 0) words.insert(words.end(), declarations.begin(), declarations.end());
        const std::string k = ClosestName(w.text, words);
        if (k.empty() || k == w.text) return;
        e.note = "did you mean `" + k + "`?";
        e.fix = k;
        e.fixOf = w.text;
    }
    bool LastOnLine(std::size_t k) const { return k + 1 >= t_.size() || t_[k + 1].line != t_[k].line; }
    bool ClosedOnLine(std::size_t k) const {
        int open = 0;
        for (std::size_t j = k; j < t_.size() && t_[j].line == t_[k].line; ++j) {
            if (t_[j].type == Tok::LBrace) ++open;
            if (t_[j].type == Tok::RBrace && --open == 0) return true;
        }
        return false;
    }
    // A '}' that ends a block: the last on its line, or before `else`, `catch`, `finally`, `while`, `)`, `,` or `;`.
    bool EndsBlockHere(std::size_t k) const {
        if (LastOnLine(k)) return true;
        const Token& n = t_[k + 1];
        return n.type == Tok::Else || n.type == Tok::While || n.type == Tok::RParen || n.type == Tok::Comma ||
               n.type == Tok::Semicolon || n.type == Tok::RBrace ||
               (n.type == Tok::Ident && (n.text == "catch" || n.text == "finally"));
    }
    int bodyErrors_ = 0;  // mistakes StatementRecovering kept
    bool spill_ = false;  // the last declaration read had a mistake StatementRecovering kept
    int lastLine_ = 0;    // the line of the last mistake kept
    void ThrowFirst() {
        if (first_) throw *first_;
    }

    // ---- `when` (design note 23.4, 48): a choice made while compiling, from the build constants. Every branch is
    // parsed (so each is at least well formed); only the chosen one is kept, so the others may name what exists only
    // on another target.
    bool AtWhen() const {
        return IsWord("when") && (Peek(1).type == Tok::Ident || Peek(1).type == Tok::Not || Peek(1).type == Tok::LParen);
    }
    // or := and ('||' and)*; and := not ('&&' not)*; not := '!' not | '(' or ')' | release | debug | name (== | !=) value
    bool WhenOr() {
        bool v = WhenAnd();
        while (Is(Tok::Or)) {
            Next();
            bool r = WhenAnd();
            v = v || r;
        }
        return v;
    }
    bool WhenAnd() {
        bool v = WhenNot();
        while (Is(Tok::And)) {
            Next();
            bool r = WhenNot();
            v = v && r;
        }
        return v;
    }
    bool WhenNot() {
        if (Is(Tok::Not)) {
            Next();
            return !WhenNot();
        }
        if (Is(Tok::LParen)) {
            Next();
            bool v = WhenOr();
            Expect(Tok::RParen);
            return v;
        }
        const Token& name = Peek();
        if (name.type != Tok::Ident) Expected("a build constant (`os`, `arch`, `release`, `debug`, `panic_hook`, `object`, `freestanding` or `hosted`)");
        Next();
        if (name.text == "release") return build_.release;
        if (name.text == "debug") return !build_.release;
        if (name.text == "panic_hook") return build_.panicHook;
        if (name.text == "object") return build_.object;
        if (name.text == "freestanding") return build_.freestanding;  // design note 123
        if (name.text == "hosted") return build_.hosted;              // design note 60
        if (auto f = boolFlags_.find(name.text); f != boolFlags_.end()) return f->second;   // design note 157
        const bool isOs = name.text == "os";
        if (!isOs && name.text != "arch" && (Is(Tok::Eq) || Is(Tok::Ne)) && Peek(1).type == Tok::Ident) {
            static const std::set<std::string> builtin = {"float", "double", "int", "long", "short", "char", "bool",
                                                          "string_view", "signed", "unsigned"};
            if (builtin.count(Peek(1).text) || types_.count(Peek(1).text))  // round E2: a type choice outside a generic
                Fail("OS2123", name.line, name.column,
                     "`" + name.text + "` is not a type parameter here: `when " + name.text + " == " + Peek(1).text +
                         "` chooses by type only in a generic function or struct that has the type parameter `" +
                         name.text + "`");
        }
        if (!isOs && name.text != "arch")
            Fail("OS2099", name.line, name.column,
                 "`" + name.text + "` is not a build constant: `when` tests `os`, `arch`, `release`, `debug`, `panic_hook`, `object`, "
                 "`freestanding`, `hosted` or a top-level `const bool` of the program file (a build flag, set with `-D NAME=true`)");
        if (!Is(Tok::Eq) && !Is(Tok::Ne)) Expected("`==` or `!=` after `" + name.text + "`");
        const bool eq = Is(Tok::Eq);
        Next();
        const Token& value = Peek();
        if (value.type != Tok::Ident) Expected("a value of `" + name.text + "`");
        Next();
        const bool known = isOs ? (value.text == "linux" || value.text == "windows" || value.text == "web")
                                : (value.text == "x64" || value.text == "arm64" || value.text == "wasm32");
        if (!known)
            Fail("OS2099", value.line, value.column,
                 "`" + value.text + "` is not a value of `" + name.text + "` (" +
                     (isOs ? std::string("linux, windows or web") : std::string("x64, arm64 or wasm32")) + ")");
        const bool same = value.text == (isOs ? build_.os : build_.arch);
        return eq ? same : !same;
    }
    // ---- `when T == float { } else { }` (round E2, design note 66): a choice made per type a generic is used with.
    // The checker keeps the block of the first condition that holds for the instance it checks (the others are not
    // checked or compiled there), so one generic body can do what each type needs. A condition compares a type
    // parameter of the function or struct with a type (`==`, `!=`; round E4: a generic type's name alone, `T == List`,
    // is any of its instances, and `T == enum` a plain enum) or asks whether it meets an interface or a constraint
    // (`T : json.Fields`, `T : math.Integer`, round E4), joined with `&&`, `||`, `!` and brackets; build constants (`os`,
    // `arch`, `release`, `debug`) may be mixed in and are decided here.
    struct TypeScope {  // the type parameters of the generic being read, while its body is read
        Parser& p;
        std::size_t n;
        std::size_t c;
        TypeScope(Parser& parser, const std::vector<TypeParam>& tps)
            : p(parser), n(parser.typeScope_.size()), c(parser.constScope_.size()) {
            for (const TypeParam& tp : tps)  // a `const` one is a number, not a type (`when N == 4`, design note 123)
                (tp.isConst ? p.constScope_ : p.typeScope_).push_back(tp.name);
        }
        TypeScope(const TypeScope&) = delete;
        TypeScope& operator=(const TypeScope&) = delete;
        ~TypeScope() {
            p.typeScope_.resize(n);
            p.constScope_.resize(c);
        }
    };
    bool IsTypeParamName(const Token& tk) const {
        return tk.type == Tok::Ident && std::find(typeScope_.begin(), typeScope_.end(), tk.text) != typeScope_.end();
    }
    bool IsConstParamName(const Token& tk) const {
        return tk.type == Tok::Ident && std::find(constScope_.begin(), constScope_.end(), tk.text) != constScope_.end();
    }
    static bool IsCompareTok(Tok k) {
        return k == Tok::Eq || k == Tok::Ne || k == Tok::Lt || k == Tok::Gt || k == Tok::Le || k == Tok::Ge;
    }
    // `when N == 4`, `when N % 2 == 1`, `when Strict` (design note 123): a `const` type parameter compared with a value
    // known while compiling, kept as a comparison (no `type`) for the checker to decide per copy. A `bool` parameter
    // alone is `B == true`.
    ExprP ConstChoice() {
        const Token& at = Peek();
        ExprP left = ConstSum();
        ExprP t = NewExpr(ExprKind::Binary, at.line, at.column);
        if (!IsCompareTok(Peek().type)) {
            t->op = "==";
            t->kids.push_back(std::move(left));
            ExprP yes = NewExpr(ExprKind::Bool, at.line, at.column);
            yes->boolValue = true;
            t->kids.push_back(std::move(yes));
            return t;
        }
        const Tok k = Next().type;
        t->op = k == Tok::Eq ? "==" : k == Tok::Ne ? "!=" : k == Tok::Lt ? "<" : k == Tok::Gt ? ">" : k == Tok::Le ? "<=" : ">=";
        t->kids.push_back(std::move(left));
        const Token& r = Peek();
        t->kids.push_back(r.type == Tok::True || r.type == Tok::False || r.type == Tok::Char ? Primary() : ConstSum());
        return t;
    }
    // `when` at a statement whose condition names a type parameter before its block.
    bool WhenTestsType() const {
        if (typeScope_.empty() && constScope_.empty()) return false;
        for (int o = 1;; ++o) {
            const Token& tk = Peek(o);
            if (tk.type == Tok::LBrace || tk.type == Tok::End) return false;
            if (IsTypeParamName(tk) && (Peek(o + 1).type == Tok::Eq || Peek(o + 1).type == Tok::Ne || Peek(o + 1).type == Tok::Colon))
                return true;
            if (IsConstParamName(tk)) return true;  // `when N == 4`, `when Strict` (design note 123)
        }
    }
    ExprP ChoiceOr() {
        ExprP v = ChoiceAnd();
        while (Is(Tok::Or)) {
            const Token& at = Next();
            ExprP b = NewExpr(ExprKind::Binary, at.line, at.column);
            b->op = "||";
            b->kids.push_back(std::move(v));
            b->kids.push_back(ChoiceAnd());
            v = std::move(b);
        }
        return v;
    }
    ExprP ChoiceAnd() {
        ExprP v = ChoiceNot();
        while (Is(Tok::And)) {
            const Token& at = Next();
            ExprP b = NewExpr(ExprKind::Binary, at.line, at.column);
            b->op = "&&";
            b->kids.push_back(std::move(v));
            b->kids.push_back(ChoiceNot());
            v = std::move(b);
        }
        return v;
    }
    ExprP ChoiceNot() {
        const Token& at = Peek();
        if (Is(Tok::Not)) {
            Next();
            ExprP u = NewExpr(ExprKind::Unary, at.line, at.column);
            u->op = "!";
            u->kids.push_back(ChoiceNot());
            return u;
        }
        if (Is(Tok::LParen)) {
            Next();
            ExprP v = ChoiceOr();
            Expect(Tok::RParen);
            return v;
        }
        if (IsConstParamName(at)) return ConstChoice();
        if (!IsTypeParamName(at)) {  // a build constant, decided now
            ExprP b = NewExpr(ExprKind::Bool, at.line, at.column);
            b->boolValue = WhenNot();
            return b;
        }
        Next();
        if (!Is(Tok::Eq) && !Is(Tok::Ne) && !Is(Tok::Colon)) Expected("`==`, `!=` or `:` after the type parameter `" + at.text + "`");
        ExprP t = NewExpr(ExprKind::Binary, at.line, at.column);
        // round E4: `T : I` (T meets the interface or constraint I), `T == List` (any List), `T == enum` (a plain enum)
        t->op = Is(Tok::Eq) ? "==" : Is(Tok::Ne) ? "!=" : ":";
        Next();
        ExprP name = NewExpr(ExprKind::Name, at.line, at.column);
        name->text = at.text;
        t->kids.push_back(std::move(name));
        t->type = Type(false);
        return t;
    }
    StmtP TypeChoice() {
        StmtP s = NewStmt(StmtKind::TypeChoice, Peek());
        Next();  // when
        ++depth_;
        s->choice = ChoiceOr();
        --depth_;
        if (!Is(Tok::LBrace)) Expected("'{' after the condition of `when`");
        s->thenS = Block();
        if (Is(Tok::Else)) {
            Next();
            if (AtWhen()) {
                s->elseS = WhenTestsType() ? TypeChoice() : Statement();
            } else {
                if (!Is(Tok::LBrace)) Expected("'{' after `else`");
                s->elseS = Block();
            }
        }
        return s;
    }

    // Reads `when c { A } else when d { B } else { C }`, calling branch(chosen) for each block in turn; exactly one
    // call (or none, with no else) gets chosen = true.
    template <class Branch>
    void WhenChain(Branch branch) {
        bool taken = false;
        for (;;) {
            Next();  // when
            ++depth_;
            bool c = WhenOr();
            --depth_;
            branch(c && !taken);
            taken = taken || c;
            if (!Is(Tok::Else)) return;
            Next();
            if (AtWhen()) continue;
            branch(!taken);
            return;
        }
    }
    void TopItem(ModuleFile& m) {
        if (!AtWhen()) {
            MisplacedImport();
            CheckLaterStage(Peek());  // `async function F()`: OS2011, not "a statement"
            if (!AtDeclaration() && !Is(Tok::Var) && !StartsDeclaration())
                Fail("OS2111", Peek().line, Peek().column,
                     "a module file holds declarations only; statements at the top level are for a program file (no "
                     "`module` line): move this into a function");
            Item(m);
            return;
        }
        WhenChain([&](bool chosen) {
            ModuleFile skipped;
            ModuleFile& into = chosen ? m : skipped;
            WhenBlock([&] { TopItem(into); });
        });
    }
    // The `{ ... }` of a top-level `when` branch: `item()` reads each thing in it (no `import` there).
    template <class Read>
    void WhenBlock(Read item) {
        Expect(Tok::LBrace);
        while (!Is(Tok::RBrace)) {
            if (Is(Tok::End)) Expected("'}'");
            if (IsWord("import")) Fail("OS2099", Peek().line, Peek().column, "`import` goes at the top of the file, not inside `when`");
            item();
        }
        Next();
    }

    // ---- program files (design note 65): no `module` line; declarations and statements mixed at the top level.
    // A declaration word starts a declaration (it belongs to the file, as in a module file); anything else is a
    // statement of the generated `main`, in written order.
    bool AtDeclaration() const {
        if (Is(Tok::Function) || Is(Tok::At)) return true;
        if (IsWord("attribute") && Peek(1).type == Tok::Ident && Peek(1).line == Peek().line) return true;
        if ((IsWord("struct") || IsWord("class") || IsWord("enum") || IsWord("interface") || IsWord("extend") ||
             IsWord("threadlocal") || IsWord("const")) &&
            Peek(1).type == Tok::Ident)
            return true;
        if (IsWord("shareable") && IsWord("class", 1)) return true;
        if (AtTypeAlias()) return true;
        if (IsWord("async") && Peek(1).type == Tok::Function) return true;  // design note 73 (async)
        if (AtVisibility()) return true;  // design note 75 (visibility)
        if (IsWord("unsafe") && Peek(1).type != Tok::LBrace) return true;  // `unsafe { }` is a statement
        if ((IsWord("extern") || IsWord("export")) && Peek(1).type == Tok::String) return true;
        return false;
    }
    // `const assert(condition, "message")` (design note 116.4): `const`, `assert` and `(` on one line. A constant is
    // `const [Type] name = value`, so nothing else starts this way.
    bool AtConstAssert() const {
        return IsWord("const") && IsWord("assert", 1) && Peek(1).line == Peek().line && Peek(2).type == Tok::LParen &&
               Peek(2).line == Peek().line;
    }
    ExprP ConstAssertParts(std::string& message) {
        Next();  // const
        Next();  // assert
        Expect(Tok::LParen);
        ++depth_;
        ExprP cond = Expression();
        if (Is(Tok::Comma)) {
            Next();
            if (!Is(Tok::String))
                Expected("the message of `const assert`, a text in quotes (`const assert(SIZE == 8, \"SIZE must be 8\")`)");
            message = Next().text;
        }
        --depth_;
        Expect(Tok::RParen);
        EndOfStatement();
        return cond;
    }
    // `type Name = ..` and `type Name<T> = ..` (design note 116.3): `type`, a name and `=` or `<` on one line (so
    // `type` stays a usable name: `type = 1`, `kind type`).
    bool AtTypeAlias() const {
        return IsWord("type") && Peek(1).type == Tok::Ident && Peek(1).line == Peek().line &&
               (Peek(2).type == Tok::Assign || Peek(2).type == Tok::Lt) && Peek(2).line == Peek().line;
    }
    void TypeAlias(ModuleFile& m, bool isPublic) {
        Next();  // type
        AliasDecl a;
        a.isPublic = isPublic;
        a.line = Peek().line;
        a.col = Peek().column;
        a.name = ExpectPlainIdent("a name for the type");
        if (Is(Tok::Lt)) a.typeParams = TypeParams();
        for (const TypeParam& tp : a.typeParams)
            if (!tp.constraints.empty())
                Fail("OS2261", tp.line, tp.col,
                     "a type alias's parameter takes no constraint (`" + tp.name + "` is checked by the type the alias "
                     "names)");
        if (!Is(Tok::Assign)) Expected("'=' and the type `" + a.name + "` names");
        Next();
        TypeScope scope(*this, a.typeParams);
        a.target = Type();
        EndOfStatement();
        m.aliases.push_back(std::move(a));
    }
    // `defer statement` (round E8): `defer`, then on the same line a name, `{` or `if` (so `defer` stays a usable name)
    bool AtDefer() const {
        return IsWord("defer") && Peek(1).line == Peek().line &&
               (Peek(1).type == Tok::Ident || Peek(1).type == Tok::LBrace || Peek(1).type == Tok::If);
    }
    void MisplacedImport() {
        if (IsWord("import") && Peek(1).type == Tok::Ident && Peek(1).line == Peek().line)
            Fail("OS1002", Peek().line, Peek().column, "`import` lines go at the top of the file, before everything else");
    }
    void TopLevel(ModuleFile& m, std::vector<StmtP>& body) {
        MisplacedImport();
        if (AtWhen()) {
            // `when` at the top level: its declarations belong to the file; its statements run as one block (their names
            // end with it), where the `when` is written.
            const Token& at = Peek();
            WhenChain([&](bool chosen) {
                ModuleFile skipped;
                std::vector<StmtP> stmts;
                WhenBlock([&] { TopLevel(chosen ? m : skipped, stmts); });
                if (!chosen || stmts.empty()) return;
                StmtP b = NewStmt(StmtKind::Block, at);
                b->body = std::move(stmts);
                body.push_back(std::move(b));
            });
            return;
        }
        if (AtDeclaration()) {
            Item(m);
            return;
        }
        // The old declaration form (`int Add(int a) { .. }`, `void Run()`) gets OS2101, not a call statement; `repeat
        // Count() { }` is a loop (design note 125: it read as the old form of a function `Count` with result `repeat`).
        if (StartsDeclaration() && !AtDefer() && !AtRepeat()) {
            const std::size_t start = pos_;
            if (IsWord("ref") && Peek(1).type == Tok::Ident) Next();
            if (IsWord("void")) Next();
            else Type();
            if (Is(Tok::Ident) && (Peek(1).type == Tok::LParen || Peek(1).type == Tok::Lt)) OldFunction(start, pos_, false);
            pos_ = start;
        }
        body.push_back(Statement());
    }
    // The program's module name (symbols, traces): the file's stem when it is a plain name that is not a word of the
    // language, a type or an imported module's, else `program`.
    static std::string ProgramName(const std::string& path, const std::vector<ImportDecl>& imports) {
        std::size_t slash = path.find_last_of("/\\");
        std::string stem = slash == std::string::npos ? path : path.substr(slash + 1);
        std::size_t dot = stem.find('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        bool plain = !stem.empty() && !std::isdigit(static_cast<unsigned char>(stem[0]));
        for (char c : stem)
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') plain = false;
        if (plain) {
            try {
                std::vector<Token> toks = LexModule(stem);
                plain = toks.size() == 2 && toks[0].type == Tok::Ident && toks[0].text == stem;
            } catch (const CompileError&) {
                plain = false;
            }
        }
        static const std::set<std::string> taken = {"module", "import", "okay", "std", "string", "void", "var",
                                                    "ptr", "ref", "own", "this", "main", "program"};
        if (plain && (taken.count(stem) || IsPrimitiveWord(stem))) plain = false;
        for (const ImportDecl& im : imports)
            if (im.path == stem || im.alias == stem || im.path.compare(0, stem.size() + 1, stem + ".") == 0) plain = false;
        return plain ? stem : "program";
    }
    // The program's `main`, made from its top-level statements: `int` when a top-level `return` (not one inside a
    // lambda) gives a value, so that value is the exit code (a bare `return` then gives 0); else void.
    static void Returns(Stmt& s, std::vector<Stmt*>& out) {
        if (s.kind == StmtKind::Return) out.push_back(&s);
        for (StmtP& k : s.body)
            if (k) Returns(*k, out);
        for (Stmt* k : {s.thenS.get(), s.elseS.get(), s.loop.get(), s.init.get(), s.step.get()})
            if (k) Returns(*k, out);
        for (MatchArm& a : s.arms)
            if (a.body) Returns(*a.body, out);
    }
    void GeneratedMain(ModuleFile& m, std::vector<StmtP>& body) {
        if (body.empty()) return;  // only declarations: an explicit `main`, or nothing to run (the checker says)
        const Stmt& first = *body.front();
        for (const FuncDecl& f : m.funcs)
            if (f.name == "main")
                Fail("OS2110", first.line, first.col,
                     "this file has `function main()` and statements at the top level: put the statements inside "
                     "`main`, or delete `main` (the top-level statements are then the program)");
        FuncDecl g;
        g.name = "main";
        g.line = first.line;
        g.col = first.col;
        g.generated = true;
        for (const StmtP& s : body)
            if (s->kind == StmtKind::VarDecl) m.topVars.push_back(s->name);
        g.body = std::make_unique<Stmt>();
        g.body->kind = StmtKind::Block;
        g.body->line = first.line;
        g.body->col = first.col;
        g.body->body = std::move(body);
        std::vector<Stmt*> returns;
        Returns(*g.body, returns);
        bool value = false;
        for (Stmt* r : returns)
            if (r->expr) value = true;
        if (value) {
            g.result = std::make_unique<TypeRef>();
            g.result->name = "int";
            g.result->line = first.line;
            g.result->col = first.col;
            for (Stmt* r : returns)
                if (!r->expr) {
                    r->expr = std::make_unique<Expr>();
                    r->expr->kind = ExprKind::Int;
                    r->expr->text = "0";
                    r->expr->line = r->line;
                    r->expr->col = r->col;
                }
        }
        m.funcs.push_back(std::move(g));
        m.generatedMain = true;
    }

    // The source text, for interpolated strings: their inner text is read again from it, escapes and all (the shared
    // lexer's token has the escapes it knows already turned into bytes).
    void SetSource(const std::string* src) {
        src_ = src;
        lineStart_.assign(1, 0);
        if (src)
            for (std::size_t i = 0; i < src->size(); ++i)
                if ((*src)[i] == '\n') lineStart_.push_back(i + 1);
    }

private:
    const std::vector<Token>& t_;
    BuildConstants build_;
    std::vector<CompileError>* errors_ = nullptr;  // design note 117: the mistakes after the first (Recovering)
    std::unique_ptr<CompileError> first_;
    const std::string* src_ = nullptr;
    std::vector<std::size_t> lineStart_;
    std::size_t pos_ = 0;
    int depth_ = 0;  // open ( [ { inside an expression: line breaks do not end it there
    // In the head of `for i in a..b`, a `{` after an expression starts the loop's body, not a struct literal (design
    // note 82): `for i in 0..fx.LINES {`. noStructAt_ is the depth_ of that head (-1: none); inside ( or [ deeper than
    // it, inside any block (Block clears it) and in a `match` value's arms (MatchArms), struct literals are read as
    // usual.
    int noStructAt_ = -1;
    bool StructLitHere() const { return noStructAt_ < 0 || depth_ > noStructAt_; }
    // Where a `Name {` in that head was read as the end of the head; if what follows the body shows it was meant as a
    // struct literal (`.` or `{` right after the body's `}`), ForStatement says to put it in parentheses.
    bool refusedLit_ = false;
    Token refusedAt_{};
    bool StructLitHere(const Token& at) {
        if (StructLitHere()) return true;
        if (!refusedLit_) refusedAt_ = at;
        refusedLit_ = true;
        return false;
    }
    // How deep the parse is right now: one for every expression, unary operator, statement, type or pattern being read
    // inside another, and one for every link of an operator, cast, call, index or field chain built so far. The parser
    // and everything after it (the checker, the lowering, the language server) walk the tree recursively, so a file
    // nested deeper than this (100000 '(' or a chain of 50000 '+', found by the fuzzer, tests/fuzz/) would overflow
    // the stack and crash; it is refused with a message instead. Real programs stay far below it.
    static constexpr int kMaxNesting = 512;
    int nest_ = 0;
    struct Deeper {  // raises nest_ for as long as it lives
        Parser& p;
        int n = 0;
        explicit Deeper(Parser& parser) : p(parser) {}
        Deeper(const Deeper&) = delete;
        Deeper& operator=(const Deeper&) = delete;
        ~Deeper() { p.nest_ -= n; }
        void Add() {
            ++n;
            if (++p.nest_ > kMaxNesting)
                Fail("OS1002", p.Peek().line, p.Peek().column,
                     "nested too deeply: more than " + std::to_string(kMaxNesting) +
                         " levels of brackets, blocks or operators in one place");
        }
    };
    std::set<std::string> structs_;
    std::set<std::string> types_;
    Attributes pending_;  // the attributes read before the item being read (round E3)
    bool usesDynamic_ = false;  // the word `dynamic` is in the file (Frontend.cpp then loads okay.dynamic)
    std::vector<std::string> typeScope_;  // the type parameters of the generics whose body is being read (TypeScope)
    std::vector<std::string> constScope_;  // their `const` type parameters (`when N == 4`, design note 123)
    ModuleFile* file_ = nullptr;  // the file being read (a constant array inside a function is its data, design note 155)
    FileRole role_ = FileRole::Module;
    // design note 157: the program file's top-level `const bool NAME = true|false` (after `-D`), which `when` may test
    std::map<std::string, bool> boolFlags_;
    std::set<std::string> flagsUsed_;   // the `-D` names a constant of the file took
    // A top-level constant written at the start of a line (`const bool LOG = false`, `public const ..`) whose value is
    // `true` or `false`: a build flag. In the program file a `-D NAME=VALUE` takes its place.
    void ScanBuildFlags() {
        for (std::size_t i = 0; i + 4 < t_.size(); ++i) {
            const Token& c = t_[i];
            if (c.type != Tok::Ident || c.text != "const") continue;
            const bool lineStart = i == 0 || t_[i - 1].line != c.line ||
                                   (t_[i - 1].text == "public" && (i == 1 || t_[i - 2].line != c.line));
            if (!lineStart) continue;
            std::size_t n = i + 1;
            if (t_[n].type == Tok::Ident && t_[n].text == "bool" && t_[n + 1].type == Tok::Ident) ++n;
            if (t_[n].type != Tok::Ident || t_[n + 1].type != Tok::Assign) continue;
            const Token& v = t_[n + 2];
            if ((v.type != Tok::True && v.type != Tok::False) || (t_[n + 3].line == v.line &&
                                                                                      t_[n + 3].type != Tok::Semicolon && t_[n + 3].type != Tok::End))
                continue;
            bool value = v.type == Tok::True;
            if (role_ == FileRole::Program)
                if (auto f = build_.flags.find(t_[n].text); f != build_.flags.end()) value = f->second == "true" || f->second == "1";
            boolFlags_[t_[n].text] = value;
        }
    }
    void UnusedBuildFlags() const {   // design note 157: a `-D` name with no constant to set is a mistake
        for (const auto& f : build_.flags)
            if (!flagsUsed_.count(f.first))
                Fail("OS2099", 1, 1, "`-D " + f.first + "`: the program has no top-level `const " + f.first + "` to set");
    }
    // `-D NAME=VALUE` in place of a top-level constant's value in the program file (design note 157): `true`/`false`, a
    // whole number, a number with a fraction, or else text.
    void ApplyBuildFlag(GlobalDecl& g) {
        if (role_ != FileRole::Program || !g.init) return;
        auto f = build_.flags.find(g.name);
        if (f == build_.flags.end()) return;
        flagsUsed_.insert(g.name);
        const std::string& v = f->second;
        const int line = g.init->line, col = g.init->col;
        const int kind = okayscript::BuildFlagValueKind(v);   // the same reading as `okayscript script -D` (note 195)
        const bool whole = kind == 1, real = kind == 2;
        if (kind == 0) {
            g.init = NewExpr(ExprKind::Bool, line, col);
            g.init->boolValue = v == "true";
        } else if (whole || real) {
            const bool neg = v[0] == '-';
            ExprP num = NewExpr(whole ? ExprKind::Int : ExprKind::Float, line, col);
            num->text = neg ? v.substr(1) : v;
            if (neg) {
                g.init = NewExpr(ExprKind::Unary, line, col);
                g.init->op = "-";
                g.init->kids.push_back(std::move(num));
            } else {
                g.init = std::move(num);
            }
        } else {
            g.init = NewExpr(ExprKind::Str, line, col);
            g.init->text = v;
        }
    }
    std::vector<std::map<std::string, std::string>> localConstArrays_;  // per open block: its constant arrays' names
    int localConsts_ = 0;
    bool inArm_ = false;  // the body of a `match` arm: a ',' ends it too
    bool doBody_ = false;  // the body of `do` written without braces: `while` ends it too
    bool awaitOperand_ = false;  // reading the operand of `await` (design note 73): `t catch v` is the await's catch
    bool noLambda_ = false;  // a `match` guard: `(cond) =>` there is the guard and the arm, not a lambda
    int hidden_ = 0;  // `a?.b`: the names `$o1`, `$o2`, ... of what the `T?` holds (no name of the program has a `$`)

    const Token& Peek(int o = 0) const {
        std::size_t i = pos_ + static_cast<std::size_t>(o);
        return i < t_.size() ? t_[i] : t_.back();
    }
    const Token& Next() {
        const Token& tk = t_[pos_];
        if (pos_ + 1 < t_.size()) ++pos_;
        return tk;
    }
    bool AtLineStart(int o = 0) const {
        std::size_t i = pos_ + static_cast<std::size_t>(o);
        return i > 0 && i < t_.size() && t_[i].line > t_[i - 1].line;
    }
    bool IsWord(const char* w, int o = 0) const { return Peek(o).type == Tok::Ident && Peek(o).text == w; }
    bool Is(Tok k) const { return Peek().type == k; }

    // ---- visibility (owner point 3, design note 75)
    // A visibility word before a declaration: `public` always is one; `private`, `internal` and `protected` only when a
    // declaration follows on the same line (they are names elsewhere: `internal = 3`, `print(private)`).
    bool AtVisibility(int o = 0) const {
        if (IsWord("public", o)) return true;
        if (!(IsWord("private", o) || IsWord("internal", o) || IsWord("protected", o))) return false;
        const Token& n = Peek(o + 1);
        if (n.line != Peek(o).line) return false;
        return n.type == Tok::Ident || n.type == Tok::Function || n.type == Tok::Var ||
               (n.type == Tok::LParen && ArrowAfterParens(o + 1));
    }
    // Reads the visibility word, if one is next (`written` says so); without one, the default (Private).
    Visibility ReadVisibility(bool& written) {
        written = false;
        if (!AtVisibility()) return Visibility::Private;
        const Token& w = Next();
        written = true;
        if (w.text == "protected")
            Fail("OS2191", w.line, w.column,
                 "`protected` would mean \"seen by the types that inherit from this one\", and OkayScript types do not "
                 "inherit (a struct or a class takes interfaces, not a base type): write `private` (the type's own code, "
                 "the default for a member), `internal` (this module) or `public`");
        if (AtVisibility())
            Fail("OS2192", Peek().line, Peek().column, "one visibility word is enough: `" + w.text + "` is already written");
        return w.text == "public" ? Visibility::Public : w.text == "internal" ? Visibility::Internal : Visibility::Private;
    }

    static std::string Describe(const Token& tk) {
        switch (tk.type) {
        case Tok::Ident: return "'" + tk.text + "'";
        case Tok::Number: return "'" + tk.text + "'";
        case Tok::String: return "a string";
        case Tok::Char: return "a character";
        default: return TokName(tk.type);
        }
    }
    [[noreturn]] void Expected(const std::string& what) {
        Fail("OS1002", Peek().line, Peek().column, "expected " + what + ", found " + Describe(Peek()));
    }
    void Expect(Tok k) {
        if (!Is(k)) Expected(TokName(k));
        Next();
    }
    // A name was expected and one of the words the lexer reserves is there (`int in`): say so (design note 101).
    [[noreturn]] void ExpectedName(const char* what) {
        switch (Peek().type) {
        case Tok::Var: case Tok::If: case Tok::Else: case Tok::While: case Tok::For: case Tok::In: case Tok::Function:
        case Tok::Return: case Tok::True: case Tok::False: case Tok::Break: case Tok::Continue:
            Fail("OS1002", Peek().line, Peek().column,
                 std::string("expected ") + what + ", found " + Describe(Peek()) +
                     ", a word the language reserves (it is never a name): pick another name");
        default:
            Expected(what);
        }
    }
    std::string ExpectIdent(const char* what) {
        if (!Is(Tok::Ident)) ExpectedName(what);
        return Next().text;
    }
    std::string ExpectPlainIdent(const char* what) {
        if (!Is(Tok::Ident) || Peek().text.find('.') != std::string::npos) ExpectedName(what);
        return Next().text;
    }
    void EndOfStatement() {
        if (Is(Tok::Semicolon)) {
            Next();
            return;
        }
        if (Is(Tok::RBrace) || Is(Tok::End) || Is(Tok::Else) || AtLineStart()) return;  // `if (c) a() else b()`
        if (inArm_ && Is(Tok::Comma)) return;
        if (doBody_ && Is(Tok::While)) return;  // `do x++ while (c)`
        Expected("the end of the statement");
    }
    void CheckLaterStage(const Token& tk) {
        if (tk.type != Tok::Ident) return;
        if (const char* stage = LaterStage(tk.text))
            Fail("OS2011", tk.line, tk.column, "`" + tk.text + "` is not in the language yet (" + stage + ")");
    }

    // ---- the old declaration forms (2026-12-05: `function Name(params) -> T`, `constructor`, `destructor`)
    // The source text of tokens [from, to), for messages: `unsigned long`, `List<int>`, `(int) => bool`.
    std::string Spell(std::size_t from, std::size_t to) const {
        std::string s;
        bool word = false;  // the last token was a name or a number
        for (std::size_t i = from; i < to && i < t_.size(); ++i) {
            const Token& tk = t_[i];
            const bool w = tk.type == Tok::Ident || tk.type == Tok::Number;
            std::string text = w ? tk.text : tk.type == Tok::String ? "\"" + tk.text + "\"" : TokName(tk.type);
            if (!w && tk.type != Tok::String && text.size() >= 2 && text.front() == '\'') text = text.substr(1, text.size() - 2);
            if (tk.type == Tok::Comma) text += " ";
            if (tk.type == Tok::Arrow) text = " => ";
            if ((w || tk.type == Tok::String || tk.type == Tok::LParen) && word) s += " ";
            s += text;
            word = w || tk.type == Tok::String;
        }
        return s;
    }
    // A function written the old way, result type first (`long Add(long a)`, `void Run()`, `ref long At(..)`): refused
    // with what to write. `start` is its first token (`ref`, `void` or the type), `nameAt` its name.
    [[noreturn]] void OldFunction(std::size_t start, std::size_t nameAt, bool method) {
        const Token& at = t_[start];
        const std::string name = t_[nameAt].text;
        const bool isRef = t_[start].type == Tok::Ident && t_[start].text == "ref";
        const std::size_t typeFrom = isRef ? start + 1 : start;
        const std::string type = Spell(typeFrom, nameAt);
        if (method && (name == "Init" || name == "Cleanup")) OldSpecial(at, name);
        Fail("OS2101", at.line, at.column, OldFunctionMessage(name, (isRef ? "ref " : "") + type, method));
    }
    // `Init` and `Cleanup` were the constructor and the destructor before 2026-12-05.
    [[noreturn]] void OldSpecial(const Token& at, const std::string& name) {
        Fail("OS2101", at.line, at.column, OldConstructorMessage(name, name == "Cleanup", false));
    }
    // At a member that does not start with `function`: read `[ref] T Name` or `void Name` and refuse it as the old
    // form when a `(` or `<` follows; otherwise say what was expected.
    [[noreturn]] void NotAFunction(const char* what) {
        const std::size_t start = pos_;
        if (IsWord("ref") && Peek(1).type == Tok::Ident) Next();
        if (IsWord("void")) Next();
        else Type();
        const std::size_t nameAt = pos_;
        if (Is(Tok::Ident) && (Peek(1).type == Tok::LParen || Peek(1).type == Tok::Lt)) OldFunction(start, nameAt, true);
        Fail("OS1002", t_[start].line, t_[start].column, std::string("expected ") + what + ", found " + Describe(t_[start]));
    }

    // ---- types
    // `T`, `ptr<T>`, and after either any number of `[N]` (a fixed array) or `[]` (a slice). As in C, `int[3][2]` is
    // 3 arrays of 2: the written sizes read left to right from the outside in, so `a[i][j]` has i < 3 and j < 2.
    std::unique_ptr<TypeRef> Type(bool dims = true) {
        // `const T[]` (design note 212): a read-only slice, wherever a type is written (a result, a field, a function
        // type's parameter, a local's type); a declaration's own `const` is read before its type, so it is not this
        if (IsWord("const") && (Peek(1).type == Tok::Ident || Peek(1).type == Tok::LParen) && Peek(1).line == Peek().line) {
            const Token at = Peek();
            Next();
            auto inner = Type(dims);
            if (inner->kind != TypeRef::Kind::Slice)
                Fail("OS2002", at.line, at.column,
                     "`const` before a type is for a slice (`const T[]`, a read-only view of items); a value of any other "
                     "type is changed only where it is kept, which says so itself");
            inner->readOnly = true;
            return inner;
        }
        Deeper deeper(*this);
        deeper.Add();
        auto ty = std::make_unique<TypeRef>();
        ty->line = Peek().line;
        ty->col = Peek().column;
        bool cFunc = false;
        if (StartsCFuncType()) {  // `extern "C" (T, U) => R`: the address of a C function (design note 41)
            Next();
            Next();
            cFunc = true;
        }
        if (Is(Tok::LParen)) {
            // a function type (design note 2.1): `(T, U) => R`, `() => void`
            ty->kind = TypeRef::Kind::Func;
            ty->cFunc = cFunc;
            Next();
            ++depth_;
            while (!Is(Tok::RParen)) {
                ty->args.push_back(Type());
                if (!Is(Tok::Comma)) break;
                Next();
            }
            --depth_;
            Expect(Tok::RParen);
            if (!Is(Tok::Arrow) && !cFunc && ty->args.size() >= 2) {
                // `(T, U)`: a tuple type (round E6, X18), okay.core's Tuple2<T, U> (up to four items)
                if (ty->args.size() > 4)
                    Fail("OS2162", ty->line, ty->col, "a tuple has at most 4 items: use a struct, whose fields have names");
                ty->kind = TypeRef::Kind::Named;
                ty->name = "$tuple";
                return TypeTail(std::move(ty), dims);
            }
            if (!Is(Tok::Arrow)) Expected("'=>' (a function type is written `(T, U) => R`)");
            Next();
            if (IsWord("void")) Next();
            else ty->elem = Type(dims);
            if (IsWord("throws") && !AtLineStart()) {  // `(T) => R throws E` (design note 50)
                const Token& w = Next();
                if (cFunc) Fail("OS2095", w.line, w.column, "a C function pointer cannot throw: C returns no error of ours");
                ty->error = Type(false);
            }
            return ty;
        }
        if (!Is(Tok::Ident)) Expected("a type");
        std::string word = Next().text;
        if (word == "ptr" && Is(Tok::Lt)) {
            Next();
            ty->kind = TypeRef::Kind::Ptr;
            ty->elem = Type(false);
            Expect(Tok::Gt);
        } else {
            ty->name = word;
            if (Is(Tok::Lt) && Peek().line == ty->line) TypeArgs(ty->args);
        }
        return TypeTail(std::move(ty), dims);
    }
    // What may follow a type's name: `?` (optional) and array or slice dimensions.
    std::unique_ptr<TypeRef> TypeTail(std::unique_ptr<TypeRef> ty, bool dims) {
        if (Is(Tok::Question) && Peek().line == ty->line) {  // `T?`: okay.core's Optional<T> (design note 2.1)
            Next();
            auto opt = std::make_unique<TypeRef>();
            opt->line = ty->line;
            opt->col = ty->col;
            opt->name = "Optional";
            opt->args.push_back(std::move(ty));
            ty = std::move(opt);
        }
        if (!dims || !Is(Tok::LBracket)) return ty;
        const int startLine = ty->line, startCol = ty->col;  // errors about the whole type point at its first word
        struct Dim {
            std::unique_ptr<Expr> size;
            int line, col;
        };
        std::vector<Dim> ds;
        while (Is(Tok::LBracket)) {
            Dim d;
            d.line = Peek().line;
            d.col = Peek().column;
            Next();
            if (!Is(Tok::RBracket)) {
                ++depth_;
                d.size = Expression();
                --depth_;
            }
            Expect(Tok::RBracket);
            ds.push_back(std::move(d));
        }
        for (std::size_t i = ds.size(); i-- > 0;) {
            auto wrap = std::make_unique<TypeRef>();
            wrap->line = startLine;
            wrap->col = startCol;
            wrap->kind = ds[i].size ? TypeRef::Kind::Array : TypeRef::Kind::Slice;
            wrap->size = std::move(ds[i].size);
            wrap->elem = std::move(ty);
            ty = std::move(wrap);
        }
        return ty;
    }

    // `<T, U>` after a generic's name, where a type is expected.
    // `extern "C" (`: a C function pointer type, not a declaration of a C function
    bool StartsCFuncType(int o = 0) const {
        return Peek(o).type == Tok::Ident && Peek(o).text == "extern" && Peek(o + 1).type == Tok::String &&
               Peek(o + 1).text == "C" && Peek(o + 2).type == Tok::LParen;
    }
    void TypeArgs(std::vector<std::unique_ptr<TypeRef>>& out) {
        Expect(Tok::Lt);
        for (;;) {
            out.push_back(TypeArg());
            if (!Is(Tok::Comma)) break;
            Next();
        }
        Expect(Tok::Gt);
    }
    // One type argument: a type, or a number for a `const` type parameter (design note 122): a whole-number literal,
    // `-` and a number, or arithmetic (+ - * / %, brackets) on literals and constant names (`N * 2`). A single name is
    // read as a type here (`Fixed<int, SIZE>`); the checker reads it as a constant where the parameter is `const`.
    // `>` and `<` never belong to the number, so a comparison has to be in brackets.
    std::unique_ptr<TypeRef> TypeArg() {
        const Token& at = Peek();
        if (at.type == Tok::Number || at.type == Tok::Minus) return ValueArg(ConstSum(), at);
        // design note 123: `true`, `false` and a character for a `bool` or `char` parameter, and a number that starts
        // with a bracket (`(N + 1) * 2`); `(T, U)` (a tuple) and `(T) => R` (a function) stay types
        if (at.type == Tok::True || at.type == Tok::False || at.type == Tok::Char) return ValueArg(Primary(), at);
        if (at.type == Tok::LParen && !BracketIsType()) return ValueArg(ConstSum(), at);
        std::unique_ptr<TypeRef> t = Type();
        if (t->kind == TypeRef::Kind::Named && t->args.empty() && ConstOpHere()) {
            ExprP l = NewExpr(ExprKind::Name, t->line, t->col);
            l->text = t->name;
            return ValueArg(ConstSum(std::move(l)), at);
        }
        return t;
    }
    std::unique_ptr<TypeRef> ValueArg(ExprP e, const Token& at) {
        auto t = std::make_unique<TypeRef>();
        t->kind = TypeRef::Kind::Value;
        t->line = at.line;
        t->col = at.column;
        t->size = std::move(e);
        return t;
    }
    // At `(` of a type argument: whether the brackets hold a type (a tuple `(T, U)`, a function `(T) => R`, `()`)
    // rather than a number (`(N)`, `(A + 1) * 2`): a comma at their own level, nothing inside, or `=>` after them.
    bool BracketIsType() const {
        int level = 0;
        for (int o = 0;; ++o) {
            const Tok k = Peek(o).type;
            if (k == Tok::End) return true;
            if (k == Tok::LParen) ++level;
            else if (k == Tok::RParen) {
                if (--level == 0) return o == 1 || Peek(o + 1).type == Tok::Arrow;
            } else if (k == Tok::Comma && level == 1) return true;
        }
    }
    bool ConstOpHere() const {
        Tok k = Peek().type;
        return k == Tok::Plus || k == Tok::Minus || k == Tok::Star || k == Tok::Slash || k == Tok::Percent;
    }
    ExprP ConstSum(ExprP first = nullptr) {
        ExprP l = ConstProduct(std::move(first));
        while (Is(Tok::Plus) || Is(Tok::Minus)) {
            Token op = Next();
            l = Binary(std::move(l), op, op.type == Tok::Plus ? "+" : "-", ConstProduct());
        }
        return l;
    }
    ExprP ConstProduct(ExprP first = nullptr) {
        ExprP l = first ? std::move(first) : ConstTerm();
        while (Is(Tok::Star) || Is(Tok::Slash) || Is(Tok::Percent)) {
            Token op = Next();
            l = Binary(std::move(l), op, op.type == Tok::Star ? "*" : op.type == Tok::Slash ? "/" : "%", ConstTerm());
        }
        return l;
    }
    ExprP ConstTerm() {
        Deeper deeper(*this);
        deeper.Add();
        const Token& at = Peek();
        if (at.type == Tok::Minus) {
            Next();
            ExprP e = NewExpr(ExprKind::Unary, at.line, at.column);
            e->op = "-";
            e->kids.push_back(ConstTerm());
            return e;
        }
        if (at.type == Tok::LParen) {
            Next();
            ++depth_;
            ExprP e = Expression();
            --depth_;
            Expect(Tok::RParen);
            e->parens = true;
            return e;
        }
        if (at.type != Tok::Number && at.type != Tok::Ident) Expected("a number known while compiling");
        return Primary();
    }
    // `<T, U>` after the name of a generic function, struct or enum: the type parameters.
    std::vector<TypeParam> TypeParams() {
        std::vector<TypeParam> out;
        Expect(Tok::Lt);
        for (;;) {
            TypeParam tp;
            if (IsWord("const")) {  // `const unsigned long N` (design note 122): a number instead of a type
                Next();
                tp.isConst = true;
                tp.constType = std::shared_ptr<TypeRef>(Type(false).release());
            }
            tp.line = Peek().line;
            tp.col = Peek().column;
            tp.name = ExpectPlainIdent("a type parameter name");
            for (const TypeParam& o : out)
                if (o.name == tp.name) Fail("OS2004", tp.line, tp.col, "type parameter `" + tp.name + "` is already defined");
            if (Is(Tok::Colon) && tp.isConst)
                Fail("OS2056", Peek().line, Peek().column,
                     "`" + tp.name + "` is a `const` type parameter, a number: it takes no constraint (a constraint is "
                     "an interface that a type argument implements)");
            if (Is(Tok::Assign)) {  // `const int N = 4` (design note 123)
                const Token& eq = Peek();
                if (!tp.isConst)
                    Fail("OS2056", eq.line, eq.column,
                         "only a `const` type parameter has a default value: `" + tp.name + "` is a type parameter, "
                         "give its type at each use");
                Next();
                const Token& at = Peek();
                tp.constDefault = std::shared_ptr<Expr>(
                    (at.type == Tok::True || at.type == Tok::False || at.type == Tok::Char ? Primary() : ConstSum()).release());
            } else if (!out.empty() && out.back().constDefault) {
                Fail("OS2056", tp.line, tp.col,
                     "`" + tp.name + "` comes after `" + out.back().name + "`, which has a default value: a parameter "
                     "after one with a default needs a default too (a use leaves out the last arguments only)");
            }
            if (Is(Tok::Colon)) {  // `T: Shape`, `T: Shape + Named`
                Next();
                for (;;) {
                    tp.constraints.push_back(std::shared_ptr<TypeRef>(Type(false).release()));
                    if (!Is(Tok::Plus)) break;
                    Next();
                }
            }
            out.push_back(tp);
            if (!Is(Tok::Comma)) break;
            Next();
        }
        Expect(Tok::Gt);
        return out;
    }

    // `(params) { body }` of a function or a method; a method may start with `this`, `ref this` or `own this`.
    void FuncRest(FuncDecl& f, bool bodyless = false) {
        Expect(Tok::LParen);
        if (!Is(Tok::RParen)) {
            for (bool first = true;; first = false) {
                Param p;
                p.line = Peek().line;
                p.col = Peek().column;
                if (Is(Tok::Dot) && Peek(1).type == Tok::Dot && Peek(2).type == Tok::Dot) {  // `...`: the lexer gives three '.'
                    if (!f.cExtern)
                        Fail("OS2040", p.line, p.col, "`...` (further arguments) is only for an `extern \"C\"` function");
                    if (first)
                        Fail("OS2040", p.line, p.col, "a C function with `...` needs a named parameter before it");
                    Next();
                    Next();
                    Next();
                    f.variadic = true;
                    if (!Is(Tok::RParen)) Expected("')' after `...` (it is the last parameter)");
                    break;
                }
                if (IsWord("ref") && Peek(1).type == Tok::Ident) {
                    Next();
                    p.mode = ParamMode::Ref;
                } else if (IsWord("own") && (Peek(1).type == Tok::Ident || Peek(1).type == Tok::LParen)) {  // `own (T) => R f`
                    Next();
                    p.mode = ParamMode::Own;
                }
                if (IsWord("this") && (Peek(1).type == Tok::Comma || Peek(1).type == Tok::RParen)) {
                    if (f.isMethod && (f.name == "Init" || f.name == "Cleanup"))
                        Fail("OS2055", Peek().line, Peek().column,
                             f.name == "Init" ? "a constructor has no `this` parameter: it always fills in the value being made"
                                              : "a destructor has no `this` parameter: it always works on the value that ends");
                    if (!f.isMethod)
                        Fail("OS2055", Peek().line, Peek().column,
                             "`this` is a parameter of methods only (functions written inside a struct)");
                    if (!first) Fail("OS2055", Peek().line, Peek().column, "`this` must be the first parameter");
                    f.thisMode = p.mode;
                    Next();
                } else {
                    // `const T[] xs` (design note 210): a read-only slice; the function only reads its items, so a
                    // constant array may be lent to it
                    const bool readOnly = IsWord("const") && Peek(1).type == Tok::Ident && p.mode == ParamMode::Read;
                    const Token constAt = Peek();
                    if (readOnly) Next();
                    p.type = Type();
                    if (readOnly) {
                        if (p.type->kind != TypeRef::Kind::Slice)
                            Fail("OS2002", constAt.line, constAt.column,
                                 "`const` before a parameter's type is for a slice (`const T[] xs`, a read-only view of "
                                 "items); a parameter of any other type is already read-only");
                        p.type->readOnly = true;
                    }
                    p.line = Peek().line;
                    p.col = Peek().column;
                    p.name = ExpectPlainIdent("a parameter name");
                    if (p.name == "this") Fail("OS2055", p.line, p.col, "`this` has no type: write `this`, `ref this` or `own this`");
                    if (Is(Tok::Assign)) {  // a default value
                        Next();
                        ++depth_;
                        p.def = Expression();
                        --depth_;
                    }
                    f.params.push_back(std::move(p));
                }
                if (!Is(Tok::Comma)) break;
                Next();
            }
        }
        Expect(Tok::RParen);
        if (Is(Tok::ResultArrow)) {  // `-> T`, `-> ref T`: the result (none written: the function returns nothing)
            const Token& arrow = Next();
            if (IsWord("ref") && Peek(1).type == Tok::Ident) {  // `-> ref T`: a place in one of the parameters
                Next();
                f.refResult = true;
            }
            if (IsWord("void"))
                Fail("OS2101", Peek().line, Peek().column,
                     "leave out `-> void`: a function with nothing after its parameters returns nothing");
            if (Peek().line != arrow.line) Expected("the result type after `->`");
            f.result = Type();
        }
        if (IsWord("throws") && !AtLineStart()) {  // `throws E` (design note 35)
            const Token& w = Next();
            if (f.cExtern)
                Fail("OS2095", w.line, w.column, "an `extern \"C\"` function cannot throw: C returns no error of ours");
            if (!Is(Tok::Ident)) Expected("the error type after `throws` (an enum: `throws IoError`)");
            f.errorType = Type(false);
        }
        if (bodyless) {  // an interface method: what implements it has the body, or this one is its default (design note 2.3)
            if (Is(Tok::LBrace)) {
                f.body = Block();
                return;
            }
            EndOfStatement();
            return;
        }
        if (f.cExtern) {
            // A C function defined elsewhere: calling it is unsafe (design note 6.7), it has no body.
            if (Is(Tok::LBrace)) Fail("OS2040", Peek().line, Peek().column, "an `extern \"C\"` function has no body here");
            f.isUnsafe = true;
            EndOfStatement();
            return;
        }
        if (!Is(Tok::LBrace)) Expected("'{'");
        f.body = Block();
    }

    // enum Name [<T>] [: base] { Case, Case(T a, U b), Case = 5 }
    // ---- attributes (round E3, design note 67): `@name`, `@lib.name`, `@name(arg, ...)`; an argument is an expression
    // (the checker wants a constant) or a plain word.
    std::shared_ptr<Attribute> OneAttribute() {
        auto a = std::make_shared<Attribute>();
        const Token& at = Next();  // @
        a->line = at.line;
        a->col = at.column;
        if (!Is(Tok::Ident) || Peek().line != at.line || Peek().column != at.column + 1)
            Fail("OS2130", at.line, at.column, "an attribute is `@` and a name right after it: `@packed`, `@align(16)`");
        a->name = Next().text;
        while (Is(Tok::Dot) && Peek(1).type == Tok::Ident) {
            Next();
            a->name += "." + Next().text;
        }
        if (Is(Tok::LParen) && Peek().line == at.line) {
            Next();
            ++depth_;
            while (!Is(Tok::RParen)) {
                a->args.push_back(Expression());
                if (!Is(Tok::Comma)) break;
                Next();
            }
            --depth_;
            Expect(Tok::RParen);
            if (a->args.empty()) Fail("OS2130", a->line, a->col, "`@" + a->name + "()` has no arguments: leave the ( ) out");
        }
        return a;
    }
    Attributes ReadAttributes() {
        Attributes out;
        while (Is(Tok::At)) out.push_back(OneAttribute());
        return out;
    }
    // Attributes read before something that cannot take them (`extend`, `import`, a statement).
    static void NoAttributes(const Attributes& a, const char* what) {
        if (!a.empty())
            Fail("OS2130", a[0]->line, a[0]->col, std::string("an attribute cannot stand before ") + what +
                                                      ": it goes before a struct, class, enum, interface, function, "
                                                      "constant, field or enum case");
    }

    void Enum(ModuleFile& m, bool isPublic) {
        Next();  // enum
        EnumDecl en;
        en.isPublic = isPublic;
        en.line = Peek().line;
        en.col = Peek().column;
        en.name = ExpectPlainIdent("an enum name");
        if (Is(Tok::Lt)) en.typeParams = TypeParams();
        if (Is(Tok::Colon)) {
            Next();
            en.base = Type(false);
        }
        Expect(Tok::LBrace);
        int saved = depth_;
        depth_ = 1;  // the cases may be written over several lines
        en.attrs = std::move(pending_);
        pending_.clear();
        while (!Is(Tok::RBrace)) {
            if (Is(Tok::End)) Expected("'}'");
            VariantDecl v;
            v.attrs = ReadAttributes();
            v.line = Peek().line;
            v.col = Peek().column;
            v.name = ExpectPlainIdent("a case name");
            if (Is(Tok::LParen)) {
                Next();
                while (!Is(Tok::RParen)) {
                    FieldDecl fd;
                    // `Parse(from ParseError e)`: the error ParseError of a `try` call becomes this case (round E1)
                    if (IsWord("from") && Peek(1).type == Tok::Ident && Peek(1).line == Peek().line &&
                        Peek(2).type != Tok::Comma && Peek(2).type != Tok::RParen) {
                        Next();
                        fd.isFrom = true;
                    }
                    fd.type = Type();
                    fd.line = Peek().line;
                    fd.col = Peek().column;
                    fd.name = ExpectPlainIdent("a name for the case's value");
                    v.fields.push_back(std::move(fd));
                    if (!Is(Tok::Comma)) break;
                    Next();
                }
                Expect(Tok::RParen);
                if (v.fields.empty()) Fail("OS1002", v.line, v.col, "a case with ( ) needs at least one value; leave the ( ) out");
            }
            if (Is(Tok::Assign)) {
                Next();
                v.value = Expression();
            }
            en.variants.push_back(std::move(v));
            if (Is(Tok::Comma)) Next();
            else if (!Is(Tok::RBrace) && !AtLineStart()) Expected("',' or '}'");
        }
        depth_ = saved;
        Next();
        if (en.variants.empty()) Fail("OS1002", en.line, en.col, "an enum needs at least one case");
        m.enums.push_back(std::move(en));
    }

    // ---- items
    // `export "C"` / `extern "C"` (design note 6.7, section 21): `c` is 1 for export, 2 for extern, 0 for neither.
    // `extern "C" { decl... }` declares several C functions; each is a function head with no body.
    int CLinkage() {
        if (!IsWord("extern") && !IsWord("export")) return 0;
        const int c = IsWord("export") ? 1 : 2;
        const std::string word = Next().text;
        if (!Is(Tok::String)) Expected("\"C\" after `" + word + "`");
        if (Peek().text != "C")
            Fail("OS2040", Peek().line, Peek().column,
                 "`" + word + " \"" + Peek().text + "\"` is not supported: only \"C\" (the platform's C calling convention)");
        Next();
        return c;
    }

    // `export "C" "okay_vec3_" { add = Vec3.Plus, dot = Dot }` (round E8, X27): after `export "C"`, the prefix and the
    // entries, one per line or separated by commas; each is `name = Function` or `name = Type.Method`.
    void ExportListItem(ModuleFile& m) {
        ExportList l;
        l.line = Peek().line;
        l.col = Peek().column;
        l.prefix = Next().text;
        if (!Is(Tok::LBrace)) Expected("'{' after the prefix of an `export \"C\"` list");
        Next();
        while (!Is(Tok::RBrace)) {
            if (Is(Tok::End)) Expected("'}'");
            ExportListEntry e;
            e.line = Peek().line;
            e.col = Peek().column;
            e.name = ExpectPlainIdent("the C name's end after the prefix");
            if (!Is(Tok::Assign)) Expected("'=' and the function it calls (`" + e.name + " = Function`)");
            Next();
            e.targetLine = Peek().line;
            e.targetCol = Peek().column;
            const std::string target = ExpectIdent("a function, or a type and its method");  // `Vec3.Plus` is one token
            const std::size_t dot = target.find('.');
            e.target.push_back(target.substr(0, dot));
            if (dot != std::string::npos) e.target.push_back(target.substr(dot + 1));
            if (e.target.size() == 2 && (e.target[1].empty() || e.target[1].find('.') != std::string::npos))
                Fail("OS2180", e.targetLine, e.targetCol, "`" + target + "`: write a function, or a type and its method (`Vec3.Plus`)");
            l.entries.push_back(std::move(e));
            if (Is(Tok::Comma)) Next();
            else if (!Is(Tok::RBrace) && !AtLineStart()) Expected("',' or '}'");
        }
        Next();
        if (l.entries.empty()) Fail("OS2180", l.line, l.col, "an `export \"C\"` list needs at least one entry");
        m.exportLists.push_back(std::move(l));
    }

    void Item(ModuleFile& m, int c = -1) {
        pending_ = ReadAttributes();
        ItemAfterAttributes(m, c);
        NoAttributes(pending_, "this");  // what took them cleared them
    }
    void ItemAfterAttributes(ModuleFile& m, int c) {
        bool isPublic = false;
        bool isUnsafe = false;
        if (c < 0) {
            // `extern "C" (T) => R name ...`: a module variable or function whose type is a C function pointer
            c = StartsCFuncType() ? 0 : CLinkage();
            if (c == 1 && Is(Tok::String)) {  // `export "C" "prefix" { name = Target, .. }` (round E8, X27)
                NoAttributes(pending_, "an `export \"C\"` list");
                ExportListItem(m);
                return;
            }
            if (c == 2 && Is(Tok::LBrace)) {
                NoAttributes(pending_, "an `extern \"C\" { }` block (put them before each function in it)");
                Next();
                while (!Is(Tok::RBrace)) {
                    if (Is(Tok::End)) Expected("'}'");
                    Item(m, 2);
                }
                Next();
                return;
            }
        }
        if (c != 0 && (IsWord("struct") || IsWord("class") || IsWord("const") || Is(Tok::Var)))
            Fail("OS2040", Peek().line, Peek().column, "`extern \"C\"` and `export \"C\"` go with functions");
        CheckLaterStage(Peek());
        // design note 75: `public` lets other modules use the item; `internal` and `private` say what no word says (this
        // module only)
        bool visWritten = false;
        const Token& visAt = Peek();
        isPublic = ReadVisibility(visWritten) == Visibility::Public;
        if (IsWord("attribute") && Peek(1).type == Tok::Ident && Peek(1).line == Peek().line) {
            // `attribute name` (round E3): an attribute this module declares
            NoAttributes(pending_, "an attribute's declaration");
            Next();
            AttributeDecl d;
            d.isPublic = isPublic;
            d.line = Peek().line;
            d.col = Peek().column;
            d.name = ExpectPlainIdent("an attribute name");
            if (Is(Tok::LParen) && Peek().line == d.line) {  // the words it takes (round E4)
                Next();
                d.wordsListed = true;
                while (!Is(Tok::RParen)) {
                    d.words.push_back(ExpectPlainIdent("a word the attribute takes"));
                    if (!Is(Tok::Comma)) break;
                    Next();
                }
                Expect(Tok::RParen);
            }
            EndOfStatement();
            m.attributes.push_back(std::move(d));
            return;
        }
        if (AtConstAssert()) {
            NoAttributes(pending_, "`const assert`");
            if (visWritten)
                Fail("OS2262", visAt.line, visAt.column, "`" + visAt.text + "` does not go with `const assert`: it is a check, not a name");
            AssertDecl a;
            a.line = Peek().line;
            a.col = Peek().column;
            a.cond = ConstAssertParts(a.message);
            m.asserts.push_back(std::move(a));
            return;
        }
        if (AtTypeAlias()) {
            NoAttributes(pending_, "a type alias");
            if (c != 0) Fail("OS2040", Peek().line, Peek().column, "`extern \"C\"` and `export \"C\"` go with functions");
            TypeAlias(m, isPublic);
            return;
        }
        if (IsWord("struct")) {
            Struct(m, isPublic);
            return;
        }
        // `class Name { .. }` and `shareable class Name { .. }` (design note 38): reference-counted objects
        if (IsWord("class") || (IsWord("shareable") && IsWord("class", 1))) {
            bool shareable = IsWord("shareable");
            if (shareable) Next();
            Struct(m, isPublic, true, shareable);
            return;
        }
        if (IsWord("enum")) {
            Enum(m, isPublic);
            return;
        }
        if (IsWord("interface")) {
            Interface(m, isPublic);
            return;
        }
        if (IsWord("extend") && Peek(1).type == Tok::Ident) {
            NoAttributes(pending_, "`extend`");
            if (visWritten)
                Fail("OS2192", visAt.line, visAt.column, "`" + visAt.text + "` goes with the methods inside `extend`, not with `extend`");
            Extend(m);
            return;
        }
        if (IsWord("unsafe")) {
            Next();
            isUnsafe = true;
        }
        // `async function F(..)` (design note 73): its calls give a Task; it runs as a state machine on okay.async's workers
        bool isAsync = false;
        if (IsWord("async") && Peek(1).type == Tok::Function) {
            if (c > 0) Fail("OS2201", Peek().line, Peek().column, "an `async function` cannot be a C function (`export \"C\"` or `extern \"C\"`)");
            Next();
            isAsync = true;
        }
        // `threadlocal T name`: a module variable with one copy per thread (design note 30)
        bool isThreadLocal = false;
        int tlLine = Peek().line, tlCol = Peek().column;
        if (IsWord("threadlocal") && Peek(1).type == Tok::Ident) {
            Next();
            isThreadLocal = true;
        }
        CheckLaterStage(Peek());
        if (IsWord("const")) {
            if (isUnsafe) Fail("OS1002", Peek().line, Peek().column, "`unsafe` goes with a function, not a constant");
            if (isThreadLocal) Fail("OS2085", tlLine, tlCol, "`threadlocal` goes with a module variable, not a constant");
            Next();
            GlobalDecl g;
            g.attrs = std::move(pending_);
            pending_.clear();
            g.isConst = true;
            g.isPublic = isPublic;
            ConstDeclRest(g);
            EndOfStatement();
            ApplyBuildFlag(g);   // `-D NAME=VALUE` (design note 157)
            m.globals.push_back(std::move(g));
            return;
        }
        FuncDecl f;
        f.attrs = std::move(pending_);
        pending_.clear();
        f.isPublic = isPublic;
        f.isUnsafe = isUnsafe;
        f.cExport = c == 1;
        f.cExtern = c == 2;
        f.isAsync = isAsync;
        if (Is(Tok::Function)) {  // `function Name<T>(params) -> R throws E { body }`
            if (isThreadLocal) Fail("OS2085", tlLine, tlCol, "`threadlocal` goes with a module variable, not a function");
            Next();
            f.line = Peek().line;
            f.col = Peek().column;
            f.name = ExpectPlainIdent("a function name");
            if (Is(Tok::Lt)) f.typeParams = TypeParams();
            TypeScope scope(*this, f.typeParams);
            FuncRest(f);
            m.funcs.push_back(std::move(f));
            return;
        }
        const std::size_t start = pos_;
        bool isVar = false;
        if (IsWord("ref") && Peek(1).type == Tok::Ident) {
            Next();
            f.refResult = true;
            f.result = Type();
        } else if (IsWord("void")) {
            Next();
        } else if (Is(Tok::Var)) {
            Next();
            isVar = true;
        } else {
            f.result = Type();
        }
        f.line = Peek().line;
        f.col = Peek().column;
        const std::size_t nameAt = pos_;
        f.name = ExpectPlainIdent(c != 0 ? "`function`" : "a variable name");
        if (!isVar && (Is(Tok::LParen) || Is(Tok::Lt))) OldFunction(start, nameAt, false);
        if (f.refResult) Fail("OS1002", t_[start].line, t_[start].column, "only a function can have a `ref` result");
        {
            // A module-level variable: `int count = 0`, `var total = 5`, or `int[8] cells` (zero until set).
            if (c != 0) Fail("OS2040", f.line, f.col, "`extern \"C\"` and `export \"C\"` go with functions");
            if (isUnsafe) Fail("OS1002", f.line, f.col, "`unsafe` goes with a function, not a variable");
            if (!f.result && !isVar) Fail("OS1002", f.line, f.col, "a variable needs a type, or `var` and a value");
            GlobalDecl g;
            g.attrs = std::move(f.attrs);
            g.isPublic = isPublic;
            g.isThreadLocal = isThreadLocal;
            g.type = std::move(f.result);
            g.line = f.line;
            g.col = f.col;
            g.name = f.name;
            if (Is(Tok::Assign)) {
                Next();
                g.init = Expression();
            } else if (isVar) {
                Expected("'=' (`var` takes its type from a value)");
            }
            EndOfStatement();
            m.globals.push_back(std::move(g));
        }
    }

    // `function Name(params) -> R { body }` inside a struct, a class or `extend`, or without the body inside an interface.
    FuncDecl Method(bool isPublic, bool isUnsafe, bool bodyless) {
        if (!Is(Tok::Function)) NotAFunction("`function`, `constructor` or `destructor`");
        Next();
        FuncDecl f;
        f.isMethod = true;
        f.isPublic = isPublic;
        f.vis = isPublic ? Visibility::Public : Visibility::Private;
        f.isUnsafe = isUnsafe;
        f.line = Peek().line;
        f.col = Peek().column;
        f.name = ExpectPlainIdent("a method name");
        if (f.name == "Init" || f.name == "Cleanup") OldSpecial(t_[pos_ - 1], f.name);
        if (f.name == "constructor" || f.name == "destructor")
            Fail("OS2101", f.line, f.col, "a " + f.name + " is written without `function`: `" + f.name + "(...) { ... }`");
        if (Is(Tok::Lt)) f.typeParams = TypeParams();  // round E6 (X10): a method's own type parameters
        FuncRest(f, bodyless);
        return f;
    }
    // `constructor(params) { body }` or `destructor() { body }` in a struct, a class or `extend`. Inside the compiler
    // they are the methods named Init and Cleanup (names nobody can write any more), which take `ref this`.
    bool AtSpecial() const { return (IsWord("constructor") || IsWord("destructor")) && Peek(1).type == Tok::LParen; }
    FuncDecl Special(bool isPublic, bool isUnsafe) {
        const Token& w = Next();
        const bool ctor = w.text == "constructor";
        FuncDecl f;
        f.isMethod = true;
        f.isPublic = isPublic;
        f.vis = isPublic ? Visibility::Public : Visibility::Private;
        f.isUnsafe = isUnsafe;
        f.line = w.line;
        f.col = w.column;
        f.name = ctor ? "Init" : "Cleanup";
        f.thisMode = ParamMode::Ref;
        const Token& open = Peek();
        FuncRest(f);
        if (f.result)
            Fail("OS2046", f.result->line, f.result->col,
                 std::string("a ") + w.text + " has no result type: it " +
                     (ctor ? "fills in the value being made" : "runs when the value ends"));
        if (!ctor && (!f.params.empty() || f.variadic))
            Fail("OS2046", open.line, open.column, "a destructor takes no parameters: `destructor() { ... }`");
        return f;
    }
    // interface Name { R Method(this, T a) ... } (section 29): method declarations without bodies.
    void Interface(ModuleFile& m, bool isPublic) {
        Next();  // interface
        InterfaceDecl d;
        d.attrs = std::move(pending_);
        pending_.clear();
        d.isPublic = isPublic;
        d.line = Peek().line;
        d.col = Peek().column;
        d.name = ExpectPlainIdent("an interface name");
        if (Is(Tok::Lt)) d.typeParams = TypeParams();  // `interface Container<T>`, `interface Ranked<T: Ordered>` (note 122)
        if (Is(Tok::Colon)) {  // the interface it extends
            Next();
            d.base = std::shared_ptr<TypeRef>(Type(false).release());
            while (Is(Tok::Comma)) {  // `interface C : A, B` (round E6, X11)
                Next();
                d.moreBases.push_back(std::shared_ptr<TypeRef>(Type(false).release()));
            }
        }
        Expect(Tok::LBrace);
        while (!Is(Tok::RBrace)) {
            if (Is(Tok::End)) Expected("'}'");
            Attributes ma = ReadAttributes();
            if (AtVisibility())
                Fail("OS2192", Peek().line, Peek().column,
                     "an interface's methods are public (anyone holding the interface may call them): leave out `" +
                         Peek().text + "`");
            if (AtSpecial())
                Fail("OS2046", Peek().line, Peek().column, "an interface has no " + Peek().text + ": the types that implement it do");
            FuncDecl f = Method(true, false, true);
            if (!f.typeParams.empty())  // round E6: a call through an interface value cannot pick a copy
                Fail("OS2160", f.line, f.col, "an interface method cannot have type parameters of its own: a call through "
                                              "an interface value would not know which copy to run (make it a function, "
                                              "or a method of the types themselves)");
            f.attrs = std::move(ma);
            // a `ref` result only in an interface that is a constraint (its methods take or give Self): the checker
            d.methods.push_back(std::move(f));
        }
        Next();
        m.interfaces.push_back(std::move(d));
    }

    // The word w, if it is next: read it and say so.
    bool TakeWord(const char* w) {
        if (!IsWord(w)) return false;
        Next();
        return true;
    }
    // `: I, J` after a struct's or an `extend`'s name: the interfaces it implements (none without the colon).
    std::vector<std::shared_ptr<TypeRef>> Implemented() {
        std::vector<std::shared_ptr<TypeRef>> out;
        if (!Is(Tok::Colon)) return out;
        Next();
        for (;;) {
            out.push_back(std::shared_ptr<TypeRef>(Type(false).release()));
            if (!Is(Tok::Comma)) break;
            Next();
        }
        return out;
    }

    // extend Name [: I, J] { methods }
    void Extend(ModuleFile& m) {
        Next();  // extend
        ExtendDecl d;
        d.line = Peek().line;
        d.col = Peek().column;
        d.target = Type(false);
        d.implements = Implemented();
        Expect(Tok::LBrace);
        while (!Is(Tok::RBrace)) {
            if (Is(Tok::End)) Expected("'}'");
            Attributes ma = ReadAttributes();
            const Token& start = Peek();
            bool visWritten = false;
            const Visibility vis = ReadVisibility(visWritten);
            const bool memberUnsafe = TakeWord("unsafe");
            const bool memberPublic = vis == Visibility::Public;
            d.methods.push_back(AtSpecial() ? Special(memberPublic, memberUnsafe) : Method(memberPublic, memberUnsafe, false));
            Member(d.methods.back(), vis, visWritten, start);
            d.methods.back().attrs = std::move(ma);
        }
        Next();
        m.extends.push_back(std::move(d));
    }

    // A method, constructor or destructor read in a struct, a class or `extend`: its visibility and where it starts.
    void Member(FuncDecl& f, Visibility vis, bool written, const Token& start) {
        if (written && f.name == "Cleanup")
            Fail("OS2192", start.line, start.column,
                 "a destructor has no visibility: it runs wherever the value ends, called by nobody; leave out `" +
                     start.text + "`");
        f.vis = vis;
        f.isPublic = vis == Visibility::Public;
        f.visWritten = written;
        f.declLine = start.line;
        f.declCol = start.column;
    }

    // `T Name { get { .. } set { .. } }` after the type and the name (design note 75): `get => expr` for a short
    // getter; an accessor may start with a visibility word of its own (`private set { .. }`), no wider than the
    // property's (the checker). The accessors become methods named "get_Name" (`this` read) and "set_Name" (`ref this`,
    // one parameter `T value`).
    // The type written at token `at` again (an accessor's own copy of the property's type).
    std::unique_ptr<TypeRef> TypeAgain(std::size_t at) {
        const std::size_t save = pos_;
        pos_ = at;
        std::unique_ptr<TypeRef> t = Type();
        pos_ = save;
        return t;
    }
    void Property(StructDecl& s, FieldDecl& fd, bool isUnsafe, std::size_t typeAt) {
        PropertyDecl pd;
        pd.name = fd.name;
        pd.line = fd.line;
        pd.col = fd.col;
        pd.vis = fd.vis;
        pd.visWritten = fd.visWritten;
        pd.declLine = fd.declLine;
        pd.declCol = fd.declCol;
        const Token& open = Next();  // {
        while (!Is(Tok::RBrace)) {
            if (Is(Tok::End)) Expected("'}'");
            const Token& accStart = Peek();
            bool accWritten = false;
            Visibility accVis = pd.vis;
            if (AtVisibility() || ((IsWord("private") || IsWord("internal") || IsWord("protected")) &&
                                   (IsWord("get", 1) || IsWord("set", 1)))) {
                if (IsWord("protected")) ReadVisibility(accWritten);  // refused
                const Token& w = Next();
                accWritten = true;
                accVis = w.text == "public" ? Visibility::Public : w.text == "internal" ? Visibility::Internal : Visibility::Private;
            }
            if (!(IsWord("get") || IsWord("set"))) {
                if (Is(Tok::Semicolon) || Is(Tok::Ident))
                    Fail("OS2199", Peek().line, Peek().column,
                         "a property's accessors are `get { .. }`, `get => value` and `set { .. }`" +
                             std::string(Is(Tok::Semicolon) ? " (a property without bodies is a field: write `T name`)" : ""));
                Expected("`get` or `set`");
            }
            const Token& w = Next();
            const bool get = w.text == "get";
            if (Is(Tok::Semicolon) || Is(Tok::RBrace) || IsWord("get") || IsWord("set"))
                Fail("OS2199", w.line, w.column,
                     "a property's accessors have bodies (`get => w`, `set { w = value }`): one without them is a field, "
                     "written `T name`");
            if ((get && pd.hasGet) || (!get && pd.hasSet))
                Fail("OS2199", w.line, w.column, "`" + pd.name + "` already has a `" + w.text + "` accessor");
            FuncDecl f;
            f.isMethod = true;
            f.isUnsafe = isUnsafe;
            f.line = w.line;
            f.col = w.column;
            f.name = (get ? "get_" : "set_") + pd.name;  // as the script VM names them
            f.propertyOf = pd.name;
            f.vis = accVis;
            f.isPublic = accVis == Visibility::Public;
            f.visWritten = accWritten;
            f.declLine = accStart.line;
            f.declCol = accStart.column;
            if (get) {
                f.result = TypeAgain(typeAt);
                f.thisMode = ParamMode::Read;
            } else {
                f.thisMode = ParamMode::Ref;
                Param p;
                p.type = TypeAgain(typeAt);
                p.name = "value";
                p.line = w.line;
                p.col = w.column;
                f.params.push_back(std::move(p));
            }
            if (Is(Tok::Arrow)) {  // `get => expr`
                const Token& arrow = Next();
                if (!get)
                    Fail("OS2199", arrow.line, arrow.column, "a `set` accessor is written with a body: `set { x = value }`");
                StmtP body = NewStmt(StmtKind::Block, arrow);
                StmtP ret = NewStmt(StmtKind::Return, Peek());
                ret->expr = Expression();
                body->body.push_back(std::move(ret));
                f.body = std::move(body);
                if (Is(Tok::Semicolon)) Next();
            } else {
                if (!Is(Tok::LBrace)) Expected("'{' (the accessor's body) or `=>`");
                f.body = Block();
            }
            (get ? pd.hasGet : pd.hasSet) = true;
            s.methods.push_back(std::move(f));
        }
        Next();  // }
        if (!pd.hasGet && !pd.hasSet)
            Fail("OS2199", open.line, open.column, "a property needs a `get` or a `set` accessor (or both)");
        pd.type = std::move(fd.type);
        s.props.push_back(std::move(pd));
    }

    void Struct(ModuleFile& m, bool isPublic, bool isClass = false, bool isShareable = false) {
        Next();  // struct or class
        StructDecl s;
        s.attrs = std::move(pending_);
        pending_.clear();
        s.isPublic = isPublic;
        s.isClass = isClass;
        s.isShareable = isShareable;
        s.line = Peek().line;
        s.col = Peek().column;
        s.name = ExpectPlainIdent(isClass ? "a class name" : "a struct name");
        if (Is(Tok::Lt)) s.typeParams = TypeParams();
        TypeScope scope(*this, s.typeParams);
        s.implements = Implemented();
        Expect(Tok::LBrace);
        while (!Is(Tok::RBrace)) {
            if (Is(Tok::End)) Expected("'}'");
            Attributes ma = ReadAttributes();
            bool memberUnsafe = false;
            const Token& start = Peek();
            bool visWritten = false;
            const Visibility vis = ReadVisibility(visWritten);  // design note 75: private when none is written
            const bool memberPublic = vis == Visibility::Public;
            bool weak = false;
            if (IsWord("weak") && Peek(1).type == Tok::Ident) {  // `weak Node parent` (design note 38)
                Next();
                weak = true;
            }
            if (IsWord("unsafe")) {
                Next();
                memberUnsafe = true;
            }
            if (!weak && AtSpecial()) {
                s.methods.push_back(Special(memberPublic, memberUnsafe));
                Member(s.methods.back(), vis, visWritten, start);
                s.methods.back().attrs = std::move(ma);
                continue;
            }
            if (!weak && IsWord("async") && Peek(1).type == Tok::Function)
                Fail("OS2201", Peek().line, Peek().column,
                     "an async method is not done yet: write an `async function` that takes the value with `own`");
            if (!weak && (Is(Tok::Function) || IsWord("void") || memberUnsafe || (IsWord("ref") && Peek(1).type == Tok::Ident))) {
                s.methods.push_back(Method(memberPublic, memberUnsafe, false));  // a method
                Member(s.methods.back(), vis, visWritten, start);
                s.methods.back().attrs = std::move(ma);
                continue;
            }
            if (!weak && !memberUnsafe && AtEvent()) {  // `event Died(int hp)`: a field of the event type
                FieldDecl ev;
                ev.attrs = std::move(ma);
                ev.vis = vis;  // design note 75: an event field is a field (private unless a word says otherwise)
                ev.visWritten = visWritten;
                ev.declLine = start.line;
                ev.declCol = start.column;
                ev.type = EventType(ev.name, ev.line, ev.col);
                ev.init = NewExpr(ExprKind::StructLit, ev.line, ev.col);  // starts empty
                ev.init->text = "$event";
                EndOfStatement();
                s.fields.push_back(std::move(ev));
                continue;
            }
            FieldDecl fd;
            fd.attrs = std::move(ma);
            fd.isWeak = weak;
            fd.vis = vis;
            fd.visWritten = visWritten;
            fd.declLine = start.line;
            fd.declCol = start.column;
            const std::size_t typeAt = pos_;
            fd.type = Type();
            fd.line = Peek().line;
            fd.col = Peek().column;
            const std::size_t nameAt = pos_;
            fd.name = ExpectPlainIdent("a field name");
            if (!weak && (Is(Tok::LParen) || Is(Tok::Lt)) && Peek().line == fd.line)  // (a `(` on the next line: a function type)
                OldFunction(typeAt, nameAt, true);
            if (Is(Tok::LBrace) && Peek().line == fd.line) {  // `T Name { get .. set .. }`: a property (design note 75)
                if (weak) Fail("OS2199", fd.line, fd.col, "a property cannot be `weak`: only a field holds a reference");
                if (!ma.empty() || !fd.attrs.empty())
                    NoAttributes(fd.attrs, "a property (put them on the fields it reads)");
                Property(s, fd, memberUnsafe, typeAt);
                continue;
            }
            if (Is(Tok::Assign)) {  // a starting value
                Next();
                fd.init = Expression();
            }
            EndOfStatement();
            s.fields.push_back(std::move(fd));
        }
        Next();
        m.structs.push_back(std::move(s));
    }

    // ---- statements
    StmtP NewStmt(StmtKind k, const Token& at) {
        auto s = std::make_unique<Stmt>();
        s->kind = k;
        s->line = at.line;
        s->col = at.column;
        return s;
    }

    // ---- events (design note 73, section 73.9)
    // `event Name(T a, U b)`: at the `event` word. The type is "$event" over the function type (T, U) => void, which
    // the checker reads as okay.core's Event<(T, U) => void>. The parameter names are for the reader only.
    bool AtEvent() const {
        return IsWord("event") && Peek(1).type == Tok::Ident && Peek(1).line == Peek().line &&
               Peek(2).type == Tok::LParen && Peek(2).line == Peek().line;
    }
    bool AtEmit() const {
        return IsWord("emit") && Peek(1).type == Tok::Ident && Peek(1).line == Peek().line && Peek(2).type != Tok::Assign;
    }
    std::unique_ptr<TypeRef> EventType(std::string& name, int& line, int& col) {
        const Token& w = Next();  // `event`
        line = Peek().line;
        col = Peek().column;
        name = ExpectPlainIdent("an event name");
        auto fn = std::make_unique<TypeRef>();
        fn->kind = TypeRef::Kind::Func;
        fn->line = w.line;
        fn->col = w.column;
        Expect(Tok::LParen);
        ++depth_;
        while (!Is(Tok::RParen)) {
            if (IsWord("ref") || IsWord("own") || IsWord("borrow"))
                Fail("OS2222", Peek().line, Peek().column,
                     "an event's parameters are read only: its handlers get the values lent (no `" + Peek().text + "`)");
            fn->args.push_back(Type());
            if (Is(Tok::Ident) && !Is(Tok::Comma)) Next();  // the parameter's name
            if (!Is(Tok::Comma)) break;
            Next();
        }
        --depth_;
        Expect(Tok::RParen);
        if ((Is(Tok::ResultArrow) || Is(Tok::Arrow)) && !AtLineStart())
            Fail("OS2223", Peek().line, Peek().column,
                 "an event gives no result: its handlers return nothing (`event " + name + "(..)` with no `->`)");
        auto ev = std::make_unique<TypeRef>();
        ev->kind = TypeRef::Kind::Named;
        ev->name = "$event";
        ev->line = w.line;
        ev->col = w.column;
        ev->args.push_back(std::move(fn));
        return ev;
    }
    // A local `event Name(..)`: a variable of the event type, empty to start with.
    StmtP EventStatement(const Token& at) {
        StmtP s = NewStmt(StmtKind::VarDecl, at);
        s->declType = EventType(s->name, s->nameLine, s->nameCol);
        s->expr = NewExpr(ExprKind::StructLit, at.line, at.column);
        s->expr->text = "$event";  // the checker makes it an empty Event<F> of the declared type
        EndOfStatement();
        return s;
    }
    // `emit x.Died(args)`: an expression statement whose call has op "emit" (the checker writes the loop over the
    // handlers).
    StmtP EmitStatement(const Token& at) {
        const Token& w = Next();
        StmtP s = NewStmt(StmtKind::ExprStmt, at);
        s->expr = Expression();
        if (s->expr->kind != ExprKind::Call || s->expr->spawn || s->expr->tryKind != 0 || s->expr->orElse)
            Fail("OS2220", w.line, w.column, "`emit` raises an event with its arguments in parentheses: `emit Died(5)`, "
                                                 "`emit player.Hit(damage)`");
        s->expr->op = "emit";
        EndOfStatement();
        return s;
    }

    StmtP Block() {
        StmtP b = NewStmt(StmtKind::Block, Peek());
        Expect(Tok::LBrace);
        localConstArrays_.emplace_back();   // the constant arrays this block declares (design note 155)
        struct PopConsts { std::vector<std::map<std::string, std::string>>& v; ~PopConsts() { v.pop_back(); } } popConsts{localConstArrays_};
        int saved = depth_;
        int savedNoStruct = noStructAt_;
        depth_ = 0;
        noStructAt_ = -1;
        while (!Is(Tok::RBrace)) {
            if (Is(Tok::End)) Expected("'}'");
            if (errors_) {
                StatementRecovering(*b);
                continue;
            }
            b->body.push_back(Statement());
        }
        depth_ = saved;
        noStructAt_ = savedNoStruct;
        Next();
        return b;
    }

    // `Name name`, `ptr<T> name`, and with array types `T[3] name`, `T[] name`, `T[2][3] name`.
    // `(` at offset `o` closes with a `)` (any brackets between) that `=>` follows: a lambda or a function type.
    bool ArrowAfterParens(int o = 0) const {
        if (Peek(o).type != Tok::LParen) return false;
        int depth = 0;
        for (int k = o;; ++k) {
            Tok t = Peek(k).type;
            if (t == Tok::End) return false;
            if (t == Tok::LParen || t == Tok::LBracket || t == Tok::LBrace) ++depth;
            if (t == Tok::RParen || t == Tok::RBracket || t == Tok::RBrace) {
                if (--depth == 0) return Peek(k + 1).type == Tok::Arrow;
            }
        }
    }
    bool StartsDeclaration() const {
        if (StartsCFuncType()) return true;  // `extern "C" (int) => int f = ...` (design note 41)
        if (Is(Tok::LParen) && !noLambda_) return ArrowAfterParens() || TupleTypeAhead();  // `(int) => int f = ...`
        if (!Is(Tok::Ident)) return false;  // a dotted name (`lib.Point p`) is a type of another module
        if (Peek().text == "spawn" && Peek(1).type == Tok::Ident && (Peek(2).type == Tok::LParen || Peek(2).type == Tok::Dot))
            return false;
        if (Peek().text == "spawn" && ArrowAfterParens(1)) return false;  // `spawn () => ..` as a statement (design note 71)
        if ((Peek().text == "try" || Peek().text == "await") && Peek(1).type == Tok::Ident && Peek(1).line == Peek().line)
            return false;  // `try F(x)` as a statement (design note 35)  // `spawn Worker(x)` as a statement (design note 30), not a variable of a type named spawn
        if (AtEvent() || AtEmit()) return false;  // `event Died(..)`, `emit Died(..)` (design note 73)
        if (Peek().text == "ptr" && Peek(1).type == Tok::Lt) return true;
        int o = 1;
        if (Peek(1).type == Tok::Lt && Peek(1).line == Peek().line) {
            // a generic type `Name<...>`: its `<` closes with a `>` on the same line, with only type words between
            int depth = 0;
            for (;; ++o) {
                Tok k = Peek(o).type;
                if (k == Tok::End || Peek(o).line != Peek().line) return false;
                if (k == Tok::Lt) ++depth;
                else if (k == Tok::Gt) {
                    if (--depth == 0) break;
                } else if (!(k == Tok::Ident || k == Tok::Comma || k == Tok::LBracket || k == Tok::RBracket ||
                             k == Tok::Number || k == Tok::LParen || k == Tok::RParen || k == Tok::Question ||
                             k == Tok::Plus || k == Tok::Minus || k == Tok::Star || k == Tok::Slash || k == Tok::Percent ||
                             k == Tok::True || k == Tok::False || k == Tok::Char)) {
                    return false;  // (round E6: a tuple type `(int, int)` as a type argument; design note 122: a
                                   // number for a `const` type parameter, `Fixed<int, N * 2>`; note 123: a bool or a char)
                }
            }
            ++o;
        }
        if (Peek(o).type == Tok::Question && Peek(o).line == Peek().line) ++o;  // `Circle? c`
        while (Peek(o).type == Tok::LBracket && Peek(o).line == Peek().line) {
            int depth = 0;
            for (;; ++o) {
                Tok k = Peek(o).type;
                if (k == Tok::End || Peek(o).line != Peek().line) return false;
                if (k == Tok::LBracket) ++depth;
                if (k == Tok::RBracket && --depth == 0) break;
            }
            ++o;
        }
        const Token& n = Peek(o);
        return n.type == Tok::Ident && n.line == Peek().line && n.text.find('.') == std::string::npos &&
               n.text != "as";
    }

    // `var x = e`, `T x = e`, `T x`; with `terminated` the statement's end is consumed.
    StmtP DeclStatement(const Token& at, bool terminated) {
        StmtP s = NewStmt(StmtKind::VarDecl, at);
        if (IsWord("ref") && (Peek(1).type == Tok::Var || Peek(1).type == Tok::Ident || Peek(1).type == Tok::LParen)) {
            Next();  // `ref var x = place`, `ref T x = place` (round E6, X21): x names the place itself
            s->byRef = true;
        }
        if (Is(Tok::Var) && Peek(1).type == Tok::LParen) {  // `var (a, b) = tuple` (round E6, X18)
            Next();
            Next();
            s->nameLine = Peek().line;
            s->nameCol = Peek().column;
            for (;;) {
                s->names.push_back(ExpectPlainIdent("a name for an item (or `_`)"));
                if (!Is(Tok::Comma)) break;
                Next();
            }
            Expect(Tok::RParen);
            if (s->names.size() < 2) Fail("OS1002", s->nameLine, s->nameCol, "`var (a, b) = ..` takes a tuple apart: name two items or more");
            s->name = s->names[0];
            if (!Is(Tok::Assign)) Expected("'=' (`var (a, b) = ..` takes the items of a tuple)");
            Next();
            s->expr = Expression();
            if (terminated) EndOfStatement();
            return s;
        }
        if (Is(Tok::Var)) Next();
        else s->declType = Type();
        s->nameLine = Peek().line;
        s->nameCol = Peek().column;
        s->name = ExpectPlainIdent("a variable name");
        if (Is(Tok::Assign)) {
            Next();
            s->expr = Expression();
        } else if (!s->declType) {
            Expected("'=' (`var` takes its type from a value)");
        }
        if (terminated) EndOfStatement();
        return s;
    }

    // An assignment, `++`/`--`, or a call; with `terminated` the statement's end is consumed.
    StmtP SimpleStatement(const Token& at, bool terminated) {
        ExprP e = Expression();
        if (WrapAssign(Tok::Plus) || WrapAssign(Tok::Minus) || WrapAssign(Tok::Star)) {  // a +%= b (round E1, X23)
            StmtP s = NewStmt(StmtKind::Assign, at);
            s->opLine = Peek().line;
            s->opCol = Peek().column;
            Tok k = Next().type;
            Next();
            s->op = k == Tok::Plus ? "+%=" : k == Tok::Minus ? "-%=" : "*%=";
            s->target = std::move(e);
            s->expr = Expression();
            if (terminated) EndOfStatement();
            return s;
        }
        if (const char* bitOp = BitAssign()) {  // a <<= b, a >>= b, a &= b, a |= b, a ^= b (design note 116)
            StmtP s = NewStmt(StmtKind::Assign, at);
            s->opLine = Peek().line;
            s->opCol = Peek().column;
            Next();
            Next();
            s->op = bitOp;
            s->target = std::move(e);
            s->expr = Expression();
            if (terminated) EndOfStatement();
            return s;
        }
        if (Is(Tok::Assign) || Is(Tok::PlusEq) || Is(Tok::MinusEq) || Is(Tok::StarEq) || Is(Tok::SlashEq) ||
            Is(Tok::PercentEq)) {
            StmtP s = NewStmt(StmtKind::Assign, at);
            s->opLine = Peek().line;
            s->opCol = Peek().column;
            Tok k = Next().type;
            s->op = k == Tok::Assign ? "=" : k == Tok::PlusEq ? "+=" : k == Tok::MinusEq ? "-=" : k == Tok::StarEq ? "*="
                  : k == Tok::SlashEq ? "/=" : "%=";
            s->target = std::move(e);
            s->expr = Expression();
            if (terminated) EndOfStatement();
            return s;
        }
        if ((Is(Tok::Inc) || Is(Tok::Dec)) && !AtLineStart()) {
            StmtP s = NewStmt(StmtKind::IncDec, at);
            s->opLine = Peek().line;
            s->opCol = Peek().column;
            s->op = Next().type == Tok::Inc ? "++" : "--";
            s->target = std::move(e);
            if (terminated) EndOfStatement();
            return s;
        }
        StmtP s = NewStmt(StmtKind::ExprStmt, at);
        s->expr = std::move(e);
        if (terminated) EndOfStatement();
        return s;
    }

    // After `const`: `[T] name = value`, or `T[N] name = [...]` / `T[] name = [...]`, a constant array (design note 82:
    // data that is only read, isConst false), the length of `T[]` taken from the literal.
    void ConstDeclRest(GlobalDecl& g) {
        if (Is(Tok::Ident) && Peek(1).type == Tok::LBracket && Peek(1).line == Peek().line) {
            // `const int[8] K = [...]`, `const int[] K = [...]`: a constant array (design note 82)
            g.type = Type();
            if (g.type->kind != TypeRef::Kind::Array && g.type->kind != TypeRef::Kind::Slice)
                Fail("OS1002", g.type->line, g.type->col, "a constant array is written `const T[N] name = [...]` or "
                                                          "`const T[] name = [...]`");
            g.isConst = false;
            g.constArray = true;
        } else if (Is(Tok::Ident) && Peek(1).type == Tok::Ident && Peek(1).line == Peek().line) {
            g.type = Type();
        }
        g.line = Peek().line;
        g.col = Peek().column;
        g.name = ExpectPlainIdent("a constant name");
        if (!Is(Tok::Assign)) Expected("'=' (a constant needs its value)");
        Next();
        g.init = Expression();
        if (g.constArray && g.type->kind == TypeRef::Kind::Slice) {  // `T[]`: the length is the literal's
            if (g.init->kind != ExprKind::ArrayLit)
                Fail("OS2020", g.init->line, g.init->col,
                     "`const T[] " + g.name + "` takes its length from an array literal `[...]`; with any other "
                     "value write the length: `const T[N] " + g.name + "`");
            if (g.init->kids.empty())
                Fail("OS2020", g.init->line, g.init->col, "a constant array holds at least one item");
            g.type->kind = TypeRef::Kind::Array;
            g.type->size = NewExpr(ExprKind::Int, g.type->line, g.type->col);
            g.type->size->text = std::to_string(g.init->kids.size());
        }
    }
    // The name a constant array declared inside a function is kept under (design note 155), where `name` is read.
    const std::string* LocalConstArray(const std::string& name) const {
        for (auto it = localConstArrays_.rbegin(); it != localConstArrays_.rend(); ++it) {
            auto f = it->find(name);
            if (f != it->end()) return &f->second;
        }
        return nullptr;
    }

    StmtP ConstStatement(const Token& at) {
        StmtP s = NewStmt(StmtKind::Const, at);
        Next();  // const
        if (Is(Tok::Ident) && Peek(1).type == Tok::LBracket && Peek(1).line == Peek().line && file_ &&
            !localConstArrays_.empty()) {
            // `const int[] L = [...]` inside a function (design note 155; C-2): the same module data as one declared
            // outside, kept under a name no program can write (`L$1`), which `L` means to the end of its block; its
            // messages say `L`. What its value may use is what a module constant's may (constants, literals, calls run
            // while compiling): a local variable is no constant.
            GlobalDecl g;
            ConstDeclRest(g);
            EndOfStatement();
            g.shownName = g.name;
            g.name += "$" + std::to_string(++localConsts_);
            if (LocalConstArray(g.shownName) || localConstArrays_.back().count(g.shownName))
                Fail("OS2004", g.line, g.col, "`" + g.shownName + "` is declared twice");
            localConstArrays_.back()[g.shownName] = g.name;
            file_->globals.push_back(std::move(g));
            return NewStmt(StmtKind::Block, at);
        }
        if (Is(Tok::Ident) && Peek(1).type == Tok::Ident && Peek(1).line == Peek().line) s->declType = Type();
        s->nameLine = Peek().line;
        s->nameCol = Peek().column;
        s->name = ExpectPlainIdent("a constant name");
        if (!Is(Tok::Assign)) Expected("'=' (a constant needs its value)");
        Next();
        s->expr = Expression();
        EndOfStatement();
        return s;
    }

    StmtP Statement() {
        Deeper deeper(*this);
        deeper.Add();
        const Token& at = Peek();
        CheckLaterStage(at);
        if (Is(Tok::LBrace)) return Block();
        if (Is(Tok::At))
            Fail("OS2130", at.line, at.column, "an attribute cannot stand before a statement: it goes before a struct, "
                                                "class, enum, interface, function, constant, field or enum case");
        if (IsWord("when") && IsWord("foreach", 1) && Peek(2).type == Tok::LParen) {
            // `when foreach (f in meta.Fields<T>()) { }` (round E3): unrolled while compiling, one copy per field
            StmtP s = NewStmt(StmtKind::FieldLoop, at);
            Next();
            Next();
            Expect(Tok::LParen);
            ++depth_;
            s->nameLine = Peek().line;
            s->nameCol = Peek().column;
            s->name = ExpectPlainIdent("a name for each field");
            Expect(Tok::In);
            s->expr = Expression();
            --depth_;
            Expect(Tok::RParen);
            if (!Is(Tok::LBrace)) Expected("'{' after `when foreach (...)`");
            s->loop = Block();
            return s;
        }
        if (AtWhen() && WhenTestsType()) return TypeChoice();
        if (AtWhen()) {  // the chosen block, as a block of its own (its names end with it); an empty one if none is chosen
            StmtP kept = NewStmt(StmtKind::Block, at);
            WhenChain([&](bool chosen) {
                if (!Is(Tok::LBrace)) Expected("'{' after the condition of `when`");
                const std::size_t globals = file_ ? file_->globals.size() : 0;
                StmtP b = Block();
                if (chosen) kept = std::move(b);
                else if (file_) file_->globals.resize(globals);   // the constant arrays of a block not chosen (note 155)
            });
            return kept;
        }
        if (AtTypeAlias())
            Fail("OS2261", at.line, at.column, "a type alias is declared in the module, outside functions");
        if (AtLoopName()) {
            // `rows: for ..` (design note 116.2): the loop's name, for `break rows` and `continue rows` inside it
            const Token name = Next();
            Next();  // :
            const Token& loopAt = Peek();
            const bool loop = Is(Tok::For) || Is(Tok::While) || IsWord("foreach") || AtRepeat() ||
                              (IsWord("do") && (Peek(1).type == Tok::LBrace || Peek(1).type == Tok::Ident));
            if (!loop)
                Fail("OS2260", name.line, name.column,
                     "`" + name.text + ":` names a loop: `for`, `foreach`, `while`, `do` or `repeat` comes after it, found " +
                         Describe(loopAt));
            StmtP s = Statement();
            s->label = name.text;
            s->labelLine = name.line;
            s->labelCol = name.column;
            return s;
        }
        if (AtRepeat()) return RepeatStatement(at);
        // `defer statement` (round E8, X25): `defer` alone at the start, then a statement on the same line (so `defer`
        // stays a usable name: `defer = 1`, `defer(x)`)
        if (AtDefer()) {
            StmtP s = NewStmt(StmtKind::Defer, at);
            Next();
            s->body.push_back(Statement());
            return s;
        }
        if (IsWord("unsafe") && Peek(1).type == Tok::LBrace) {
            Next();
            StmtP s = Block();
            s->kind = StmtKind::Unsafe;
            s->line = at.line;
            s->col = at.column;
            return s;
        }
        if (Is(Tok::If)) {
            StmtP s = NewStmt(StmtKind::If, at);
            Next();
            Expect(Tok::LParen);
            ++depth_;
            s->expr = Expression();
            --depth_;
            Expect(Tok::RParen);
            s->thenS = Statement();
            if (Is(Tok::Else)) {
                Next();
                s->elseS = Statement();
            }
            return s;
        }
        if (Is(Tok::While)) {
            StmtP s = NewStmt(StmtKind::While, at);
            Next();
            Expect(Tok::LParen);
            ++depth_;
            s->expr = Expression();
            --depth_;
            Expect(Tok::RParen);
            s->loop = Statement();
            return s;
        }
        if (IsWord("do") && (Peek(1).type == Tok::LBrace || Peek(1).type == Tok::Ident)) {
            // do <statement> while (condition): the body runs first, then the condition decides whether it runs again.
            StmtP s = NewStmt(StmtKind::DoWhile, at);
            Next();
            bool outerDo = doBody_;
            doBody_ = !Is(Tok::LBrace);
            s->loop = Statement();
            doBody_ = outerDo;
            if (!Is(Tok::While)) Expected("`while (condition)` after the body of `do`");
            Next();
            Expect(Tok::LParen);
            ++depth_;
            s->expr = Expression();
            --depth_;
            Expect(Tok::RParen);
            EndOfStatement();
            return s;
        }
        if (Is(Tok::For)) return ForStatement(at);
        if (IsWord("foreach")) return ForEachStatement(at);
        if (IsWord("switch") && Peek(1).type == Tok::LParen) return SwitchStatement(at);
        if (AtConstAssert()) {
            StmtP s = NewStmt(StmtKind::ConstAssert, at);
            s->expr = ConstAssertParts(s->name);
            return s;
        }
        if (IsWord("const") && Peek(1).type == Tok::Ident) return ConstStatement(at);
        if (IsWord("match") && Peek(1).type == Tok::LParen) return MatchStatement(at);
        if (Is(Tok::Break) || Is(Tok::Continue)) {
            StmtP s = NewStmt(Is(Tok::Break) ? StmtKind::Break : StmtKind::Continue, at);
            Next();
            LeaveName(*s, at.line);
            EndOfStatement();
            return s;
        }
        if (IsWord("throw") && !AtLineStart(1) && Peek(1).type != Tok::Assign && Peek(1).type != Tok::LParen) {
            StmtP s = NewStmt(StmtKind::Throw, at);  // throw E.Case (design note 35)
            Next();
            s->expr = Expression();
            EndOfStatement();
            return s;
        }
        if (IsWord("try") && Peek(1).type == Tok::LBrace) return TryStatement(at);
        if (Is(Tok::Return)) {
            StmtP s = NewStmt(StmtKind::Return, at);
            Next();
            if (!Is(Tok::RBrace) && !Is(Tok::Semicolon) && !Is(Tok::End) && !AtLineStart()) s->expr = Expression();
            EndOfStatement();
            return s;
        }
        if (AtEvent()) return EventStatement(at);  // design note 73
        if (AtEmit()) return EmitStatement(at);
        if (Is(Tok::Var) || StartsDeclaration()) return DeclStatement(at, true);
        if (IsWord("ref") && (Peek(1).type == Tok::Var || (Peek(1).type == Tok::Ident && Peek(2).type != Tok::Dot &&
                                                            Peek(2).type != Tok::LParen && Peek(2).type != Tok::Assign)))
            return DeclStatement(at, true);  // `ref var x = ..`, `ref T x = ..` (round E6)
        return SimpleStatement(at, true);
    }

    // try { ... } catch (E name) { ... } (design note 35): an error of a `try` call or a `throw` in the first block
    // runs the second, with the error in `name`.
    StmtP TryStatement(const Token& at) {
        StmtP s = NewStmt(StmtKind::TryCatch, at);
        Next();  // try
        s->thenS = Block();
        // `try { .. } finally { F }` (design note 212, the script VM's spelling): F runs however the block is left; it
        // is `{ defer F; .. }`, so every `defer` rule holds for it (OS2183-OS2186)
        if (IsWord("finally") && Peek(1).type == Tok::LBrace) {
            Next();
            StmtP fin = NewStmt(StmtKind::Defer, t_[pos_ - 1]);
            fin->body.push_back(Block());
            StmtP b = NewStmt(StmtKind::Block, at);
            b->body.push_back(std::move(fin));
            for (auto& st : s->thenS->body) b->body.push_back(std::move(st));
            return b;
        }
        if (!IsWord("catch")) Expected("`catch (ErrorType name) { ... }` after the `try` block");
        Next();
        Expect(Tok::LParen);
        s->declType = Type(false);
        s->nameLine = Peek().line;
        s->nameCol = Peek().column;
        s->name = ExpectPlainIdent("a name for the error");
        Expect(Tok::RParen);
        if (!Is(Tok::LBrace)) Expected("'{'");
        s->elseS = Block();
        // `catch (A a) { .. } catch (B b) { .. }` (design note 211): one more clause per error type, kept in `body` as
        // TryCatch nodes with declType, name and elseS (thenS empty); an error goes to the clause of its type
        while (IsWord("catch") && Peek(1).type == Tok::LParen) {
            StmtP c = NewStmt(StmtKind::TryCatch, Peek());
            Next();
            Expect(Tok::LParen);
            c->declType = Type(false);
            c->nameLine = Peek().line;
            c->nameCol = Peek().column;
            c->name = ExpectPlainIdent("a name for the error");
            Expect(Tok::RParen);
            if (!Is(Tok::LBrace)) Expected("'{'");
            c->elseS = Block();
            s->body.push_back(std::move(c));
        }
        if (IsWord("finally") && Peek(1).type == Tok::LBrace) {  // design note 212: `{ defer F; try .. catch .. }`
            Next();
            StmtP fin = NewStmt(StmtKind::Defer, t_[pos_ - 1]);
            fin->body.push_back(Block());
            StmtP b = NewStmt(StmtKind::Block, at);
            b->body.push_back(std::move(fin));
            b->body.push_back(std::move(s));
            return b;
        }
        return s;
    }

    // for (init; condition; step) body: each of the three may be left out; `init` may declare a variable (it lives
    // inside the loop only).
    StmtP ForStatement(const Token& at) {
        if (Peek(1).type == Tok::Ident && Peek(2).type == Tok::In) {
            // `for i in a..b body` (round E6, syntax plan point 6): the whole numbers from a up to, not including, b;
            // `for x in xs body` (design note 191): the items of a collection, the same loop as `foreach (x in xs)`
            StmtP s = NewStmt(StmtKind::ForEach, at);
            Next();
            s->nameLine = Peek().line;
            s->nameCol = Peek().column;
            s->name = ExpectPlainIdent("a name for the number");
            Next();  // in
            ++depth_;
            int savedNoStruct = noStructAt_;
            noStructAt_ = depth_;
            refusedLit_ = false;
            ExprP lo = Expression();
            s->expr = IsRange() ? RangeRest(std::move(lo)) : std::move(lo);
            noStructAt_ = savedNoStruct;
            bool refused = refusedLit_;
            Token refusedAt = refusedAt_;
            refusedLit_ = false;
            --depth_;
            s->loop = Statement();
            if (refused && pos_ > 0 && (Is(Tok::Dot) || Is(Tok::LBrace)) && Peek().line == t_[pos_ - 1].line)
                Fail("OS1002", refusedAt.line, refusedAt.column,
                     "in the head of `for i in a..b`, the `{` after `" + refusedAt.text + "` starts the loop's body; "
                     "a struct literal there goes in parentheses: `(" + refusedAt.text + " { ... })`");
            return s;
        }
        StmtP s = NewStmt(StmtKind::For, at);
        Next();
        Expect(Tok::LParen);
        ++depth_;
        if (Is(Tok::Semicolon)) {
            Next();
        } else {
            const Token& first = Peek();
            s->init = (Is(Tok::Var) || StartsDeclaration()) ? DeclStatement(first, true) : SimpleStatement(first, true);
        }
        if (!Is(Tok::Semicolon)) s->expr = Expression();
        Expect(Tok::Semicolon);
        if (!Is(Tok::RParen)) s->step = SimpleStatement(Peek(), false);
        --depth_;
        Expect(Tok::RParen);
        s->loop = Statement();
        return s;
    }

    // foreach (item in collection) body, or foreach (index, item in collection) body; `var` may stand before a name.
    StmtP ForEachStatement(const Token& at) {
        StmtP s = NewStmt(StmtKind::ForEach, at);
        Next();
        Expect(Tok::LParen);
        ++depth_;
        if (IsWord("ref") && Peek(1).type == Tok::Ident && Peek(2).type == Tok::In) {  // `foreach (ref x in xs)` (round E6)
            Next();
            s->byRef = true;
        }
        if (Is(Tok::Var)) Next();
        s->nameLine = Peek().line;
        s->nameCol = Peek().column;
        s->name = ExpectPlainIdent("a name for the item");
        if (Is(Tok::Comma)) {
            Next();
            s->idxName = s->name;
            s->idxLine = s->nameLine;
            s->idxCol = s->nameCol;
            if (IsWord("ref") && Peek(1).type == Tok::Ident && Peek(2).type == Tok::In) {  // `foreach (k, ref v in map)`
                Next();
                s->byRef = true;
            }
            if (Is(Tok::Var)) Next();
            s->nameLine = Peek().line;
            s->nameCol = Peek().column;
            s->name = ExpectPlainIdent("a name for the item");
        }
        Expect(Tok::In);
        s->expr = Expression();
        if (IsRange()) s->expr = RangeRest(std::move(s->expr));  // `foreach (i in 0..n)` (round E6)
        --depth_;
        Expect(Tok::RParen);
        s->loop = Statement();
        return s;
    }

    // switch (value) { case 1, 2: statements  case 3: statements  default: statements }. A case ends where the next
    // `case`, `default` or the closing brace starts: there is no fall-through.
    StmtP SwitchStatement(const Token& at) {
        StmtP s = NewStmt(StmtKind::Switch, at);
        Next();
        Expect(Tok::LParen);
        ++depth_;
        s->expr = Expression();
        --depth_;
        Expect(Tok::RParen);
        Expect(Tok::LBrace);
        int saved = depth_;
        depth_ = 0;
        while (!Is(Tok::RBrace)) {
            if (Is(Tok::End)) Expected("'}'");
            if (!IsWord("case") && !IsWord("default")) Expected("`case`, `default` or '}'");
            s->caseLines.push_back(Peek().line);
            s->caseCols.push_back(Peek().column);
            std::vector<ExprP> values;
            if (IsWord("case")) {
                Next();
                for (;;) {
                    values.push_back(Expression());
                    if (!Is(Tok::Comma)) break;
                    Next();
                }
            } else {
                Next();
            }
            Expect(Tok::Colon);
            StmtP body = NewStmt(StmtKind::Block, Peek());
            while (!Is(Tok::RBrace) && !IsWord("case") && !IsWord("default")) {
                if (Is(Tok::End)) Expected("'}'");
                body->body.push_back(Statement());
            }
            s->caseValues.push_back(std::move(values));
            s->body.push_back(std::move(body));
        }
        depth_ = saved;
        Next();
        return s;
    }

    // match (value) { pattern [if guard] => statement ... }: arms end at a new line, a ';' or a ','.
    // A loop's name (design note 116.2): a plain name and a `:` on one line at the start of a statement. Nothing else
    // starts that way (`case X:` and `default:` are read by the switch, a named argument is inside a call).
    bool AtLoopName() const {
        return Is(Tok::Ident) && Peek(1).type == Tok::Colon && Peek(1).line == Peek().line && !IsWord("default") &&
               !IsWord("case");
    }
    // `break rows`, `continue rows`: the name of the loop to leave or go on with, on the line of the keyword.
    void LeaveName(Stmt& s, int line) {
        if (!Is(Tok::Ident) || Peek().line != line || IsWord("until")) return;
        s.labelLine = Peek().line;
        s.labelCol = Peek().column;
        s.label = Next().text;
    }
    // `repeat` starts a loop (design note 112) only at the start of a statement and followed, on the same line, by `{`
    // (`repeat { } until (c)`) or by the start of a count: a number, a name, `-`, `~`, or a `(` when a `{` outside
    // brackets comes later on that line before any `=` (`repeat (n) {`, `repeat (P { n = 1 }).n {`). So `repeat`
    // stays a usable name: `repeat = 1`, `repeat += 2`, `repeat++`, `repeat(x)`, `bool repeat`.
    bool AtRepeat() const { return IsWord("repeat") && RepeatStartsLoop(t_, pos_); }  // the rule: Token.hpp

    // `repeat N { body }` and `repeat { body } until (condition)` (owner point 6, design note 112). Both are made into
    // loops the checker already has, so they cost what those cost:
    //   repeat N { B }                  is   for $repeatK in 0..N { B }   (N read once; zero or less runs it no time)
    //   repeat { B } until (C)          is   do { B } while (!(C))        (B runs at least once)
    // The count is read with the rule of the `for i in a..b` head: a `{` after it starts the body, not a struct literal.
    StmtP RepeatStatement(const Token& at) {
        Next();  // repeat
        if (Is(Tok::LBrace)) {
            StmtP s = NewStmt(StmtKind::DoWhile, at);
            s->loop = Block();
            if (!IsWord("until"))
                Expected("`until (condition)` after the body of `repeat { }` (or a count before the body: `repeat 3 { }`)");
            const Token& u = Next();
            Expect(Tok::LParen);
            ++depth_;
            ExprP cond = Expression();
            --depth_;
            Expect(Tok::RParen);
            ExprP neg = NewExpr(ExprKind::Unary, u.line, u.column);
            neg->op = "!";
            neg->text = "until";  // the checker names `until` in its message about a condition that is not a bool
            neg->kids.push_back(std::move(cond));
            s->expr = std::move(neg);
            EndOfStatement();
            return s;
        }
        StmtP s = NewStmt(StmtKind::ForEach, at);
        s->name = "$repeat" + std::to_string(++hidden_);
        s->nameLine = at.line;
        s->nameCol = at.column;
        const Token& countAt = Peek();
        ++depth_;
        int savedNoStruct = noStructAt_;
        noStructAt_ = depth_;
        refusedLit_ = false;
        ExprP count = Expression();
        noStructAt_ = savedNoStruct;
        bool refused = refusedLit_;
        Token refusedAt = refusedAt_;
        refusedLit_ = false;
        --depth_;
        if (!Is(Tok::LBrace)) Expected("'{' after the count of `repeat` (`repeat 3 { }`)");
        ExprP range = NewExpr(ExprKind::Range, countAt.line, countAt.column);
        range->text = "repeat";  // the checker names `repeat` in its messages about the count
        ExprP zero = NewExpr(ExprKind::Int, countAt.line, countAt.column);
        zero->text = "0";
        range->kids.push_back(std::move(zero));
        range->kids.push_back(std::move(count));
        s->expr = std::move(range);
        s->loop = Block();
        if (refused && pos_ > 0 && (Is(Tok::Dot) || Is(Tok::LBrace)) && Peek().line == t_[pos_ - 1].line)
            Fail("OS1002", refusedAt.line, refusedAt.column,
                 "in the count of `repeat`, the `{` after `" + refusedAt.text + "` starts the loop's body; "
                 "a struct literal there goes in parentheses: `(" + refusedAt.text + " { ... })`");
        return s;
    }

    StmtP MatchStatement(const Token& at) {
        StmtP s = NewStmt(StmtKind::Match, at);
        s->expr = MatchArms(*s, [&](MatchArm& arm) { arm.body = Statement(); });
        return s;
    }

    // match (value) { pattern [if guard] => value ... } as a value (round E1, X6): the arms give values (kept as the
    // Expr's kids after the value matched) instead of running statements; they end at a new line or a ','.
    ExprP MatchExpression(const Token& at) {
        ExprP e = NewExpr(ExprKind::MatchExpr, at.line, at.column);
        auto s = std::make_shared<Stmt>();
        s->kind = StmtKind::Match;
        s->line = at.line;
        s->col = at.column;
        e->kids.push_back(nullptr);
        ExprP value = MatchArms(*s, [&](MatchArm&) {
            e->kids.push_back(Expression());
            if (!Is(Tok::Comma) && !Is(Tok::RBrace) && !AtLineStart()) Expected("',', a new line or '}' after the arm's value");
        });
        e->kids[0] = std::move(value);
        e->stmt = std::move(s);
        return e;
    }

    // `match (value) { arms }` from the word `match` on, for both forms: the arms go into s (`body` reads what follows
    // each arm's `=>`); gives the value matched.
    template <class Body>
    ExprP MatchArms(Stmt& s, Body body) {
        Next();  // match
        Expect(Tok::LParen);
        ++depth_;
        ExprP value = Expression();
        --depth_;
        Expect(Tok::RParen);
        Expect(Tok::LBrace);
        int saved = depth_;
        int savedNoStruct = noStructAt_;  // a `match` value inside a `for` head: its arms read literals as usual
        bool savedArm = inArm_;
        depth_ = 0;
        noStructAt_ = -1;
        while (!Is(Tok::RBrace)) {
            if (Is(Tok::End)) Expected("'}'");
            MatchArm arm;
            arm.line = Peek().line;
            arm.col = Peek().column;
            arm.pattern = PatternAt();
            if (Is(Tok::If)) {
                Next();
                ++depth_;
                bool savedNo = noLambda_;
                noLambda_ = true;
                arm.guard = Expression();
                noLambda_ = savedNo;
                --depth_;
            }
            if (!Is(Tok::Arrow)) Expected("'=>'");
            Next();
            inArm_ = true;
            body(arm);
            inArm_ = savedArm;
            if (Is(Tok::Comma)) Next();
            s.arms.push_back(std::move(arm));
        }
        depth_ = saved;
        noStructAt_ = savedNoStruct;
        Next();
        if (s.arms.empty()) Fail("OS1002", s.line, s.col, "a `match` needs at least one arm");
        return value;
    }

    Pattern PatternAt() {
        Deeper deeper(*this);
        deeper.Add();
        Pattern p;
        p.line = Peek().line;
        p.col = Peek().column;
        if (Is(Tok::Number) || Is(Tok::String) || Is(Tok::Char) || Is(Tok::True) || Is(Tok::False) || Is(Tok::Minus)) {
            p.kind = Pattern::Kind::Literal;
            ++depth_;
            p.literal = Unary();
            --depth_;
            if (IsRange()) {  // 'a'..='z', 0..10: a range of numbers or characters (round E1, X6)
                Next();
                Next();
                if (Is(Tok::Assign) && Peek().line == p.line) {
                    Next();
                    p.inclusive = true;
                }
                p.kind = Pattern::Kind::Range;
                ++depth_;
                p.high = Unary();
                --depth_;
            }
            return p;
        }
        p.name = ExpectIdent("a pattern: `_`, a name, a literal or a case");
        if (p.name == "_") {
            p.kind = Pattern::Kind::Wild;
            return p;
        }
        p.kind = p.name.find('.') == std::string::npos ? Pattern::Kind::Bind : Pattern::Kind::Variant;
        if (Is(Tok::LParen)) {
            p.kind = Pattern::Kind::Variant;
            p.hasParens = true;
            Next();
            ++depth_;
            while (!Is(Tok::RParen)) {
                p.subs.push_back(PatternAt());
                if (!Is(Tok::Comma)) break;
                Next();
            }
            --depth_;
            Expect(Tok::RParen);
        }
        return p;
    }

    // ---- expressions
    ExprP NewExpr(ExprKind k, int line, int col) {
        auto e = std::make_unique<Expr>();
        e->kind = k;
        e->line = line;
        e->col = col;
        return e;
    }

    // An operator token continues the expression unless it starts a new line (outside brackets) and could start a
    // statement itself.
    bool Continues() const {
        if (depth_ > 0 || !AtLineStart()) return true;
        Tok k = Peek().type;
        return !(k == Tok::Star || k == Tok::LParen || k == Tok::LBracket || k == Tok::Inc || k == Tok::Dec);
    }
    // '<' '<' and '>' '>' side by side are the shift operators (the lexer has no token for them).
    bool IsShift(Tok k) const {
        return Peek().type == k && Peek(1).type == k && Peek(1).line == Peek().line &&
               Peek(1).column == Peek().column + 1;
    }

    ExprP Binary(ExprP l, const Token& opTok, const std::string& op, ExprP r) {
        ExprP e = NewExpr(ExprKind::Binary, opTok.line, opTok.column);
        e->op = op;
        e->kids.push_back(std::move(l));
        e->kids.push_back(std::move(r));
        return e;
    }

    ExprP Expression() {
        Deeper deeper(*this);
        deeper.Add();
        return Coalesce();
    }

    // a ?? b (round E1, X13): the value inside the `T?` a, or b when a is None. Below `||`; `a ?? b ?? c` is
    // a ?? (b ?? c).
    ExprP Coalesce() {
        ExprP l = Or();
        if (Is(Tok::QuestionQuestion) && Continues()) {
            Token op = Next();
            ExprP e = NewExpr(ExprKind::Coalesce, op.line, op.column);
            e->kids.push_back(std::move(l));
            e->kids.push_back(Coalesce());
            return e;
        }
        return l;
    }
    // `+%`, `-%`, `*%` (round E1, X23): the operator token k and a '%' side by side; `+%=` the same with '%='.
    bool WrapOp(Tok k) const {
        return Peek().type == k && Peek(1).type == Tok::Percent && Peek(1).line == Peek().line &&
               Peek(1).column == Peek().column + 1;
    }
    bool WrapAssign(Tok k) const {
        return Peek().type == k && Peek(1).type == Tok::PercentEq && Peek(1).line == Peek().line &&
               Peek(1).column == Peek().column + 1;
    }
    // `<<=`, `>>=`, `&=`, `|=`, `^=` (design note 116): the lexer has no tokens for them, so they are read as it
    // gives them, side by side with nothing between: '<' '<=', '>' '>=', and '&', '|' or '^' then '='. No expression
    // has those pairs, so the binary operators stop before them. Returns the statement's operator, or null.
    const char* BitAssign() const {
        const Token& a = Peek();
        const Token& b = Peek(1);
        if (b.line != a.line || b.column != a.column + 1) return nullptr;
        if (a.type == Tok::Lt && b.type == Tok::Le) return "<<=";
        if (a.type == Tok::Gt && b.type == Tok::Ge) return ">>=";
        if (b.type != Tok::Assign) return nullptr;
        return a.type == Tok::BitAnd ? "&=" : a.type == Tok::BitOr ? "|=" : a.type == Tok::BitXor ? "^=" : nullptr;
    }

    ExprP Or() {
        ExprP l = And();
        Deeper chain(*this);
        while (Is(Tok::Or) && Continues()) {
            Token op = Next();
            chain.Add();
            l = Binary(std::move(l), op, "||", And());
        }
        return l;
    }
    ExprP And() {
        ExprP l = BitOr();
        Deeper chain(*this);
        while (Is(Tok::And) && Continues()) {
            Token op = Next();
            chain.Add();
            l = Binary(std::move(l), op, "&&", BitOr());
        }
        return l;
    }
    ExprP BitOr() {
        ExprP l = BitXor();
        Deeper chain(*this);
        while (Is(Tok::BitOr) && !BitAssign() && Continues()) {
            Token op = Next();
            chain.Add();
            l = Binary(std::move(l), op, "|", BitXor());
        }
        return l;
    }
    ExprP BitXor() {
        ExprP l = BitAnd();
        Deeper chain(*this);
        while (Is(Tok::BitXor) && !BitAssign() && Continues()) {
            Token op = Next();
            chain.Add();
            l = Binary(std::move(l), op, "^", BitAnd());
        }
        return l;
    }
    ExprP BitAnd() {
        ExprP l = Equality();
        Deeper chain(*this);
        while (Is(Tok::BitAnd) && !BitAssign() && Continues()) {
            Token op = Next();
            chain.Add();
            l = Binary(std::move(l), op, "&", Equality());
        }
        return l;
    }
    ExprP Equality() {
        ExprP l = Comparison();
        Deeper chain(*this);
        while ((Is(Tok::Eq) || Is(Tok::Ne)) && Continues()) {
            Token op = Next();
            chain.Add();
            l = Binary(std::move(l), op, op.type == Tok::Eq ? "==" : "!=", Comparison());
        }
        return l;
    }
    ExprP Comparison() {
        ExprP l = Shift();
        Deeper chain(*this);
        while ((Is(Tok::Lt) || Is(Tok::Gt) || Is(Tok::Le) || Is(Tok::Ge)) && !IsShift(Tok::Lt) && !IsShift(Tok::Gt) &&
               !BitAssign() && Continues()) {
            Token op = Next();
            chain.Add();
            const char* s = op.type == Tok::Lt ? "<" : op.type == Tok::Gt ? ">" : op.type == Tok::Le ? "<=" : ">=";
            l = Binary(std::move(l), op, s, Shift());
        }
        return l;
    }
    ExprP Shift() {
        ExprP l = Additive();
        Deeper chain(*this);
        while ((IsShift(Tok::Lt) || IsShift(Tok::Gt)) && Continues()) {
            Token op = Next();
            chain.Add();
            Next();
            l = Binary(std::move(l), op, op.type == Tok::Lt ? "<<" : ">>", Additive());
        }
        return l;
    }
    ExprP Additive() {
        ExprP l = Multiplicative();
        Deeper chain(*this);
        while ((Is(Tok::Plus) || Is(Tok::Minus)) && !WrapAssign(Tok::Plus) && !WrapAssign(Tok::Minus) && Continues()) {
            bool wrap = WrapOp(Tok::Plus) || WrapOp(Tok::Minus);
            Token op = Next();
            if (wrap) Next();
            chain.Add();
            l = Binary(std::move(l), op, std::string(op.type == Tok::Plus ? "+" : "-") + (wrap ? "%" : ""), Multiplicative());
        }
        return l;
    }
    ExprP Multiplicative() {
        ExprP l = AsCast();
        Deeper chain(*this);
        while ((Is(Tok::Star) || Is(Tok::Slash) || Is(Tok::Percent)) && !WrapAssign(Tok::Star) && Continues()) {
            bool wrap = WrapOp(Tok::Star);
            Token op = Next();
            if (wrap) Next();
            chain.Add();
            l = Binary(std::move(l), op, wrap ? "*%" : op.type == Tok::Star ? "*" : op.type == Tok::Slash ? "/" : "%", AsCast());
        }
        return l;
    }
    ExprP AsCast() {
        ExprP l = Unary();
        Deeper chain(*this);
        while ((IsWord("as") || IsWord("is") || Is(Tok::Is)) && Continues()) {
            Token op = Next();
            chain.Add();
            const bool isIs = op.type == Tok::Is || op.text == "is";
            ExprP e = NewExpr(isIs ? ExprKind::IsType : ExprKind::Cast, op.line, op.column);
            e->kids.push_back(std::move(l));
            if (isIs && Is(Tok::Ident) && Peek(1).type == Tok::LParen && Peek(1).line == Peek().line) {
                // `x is Has(v)`, `t is Token.Number(n)`: a pattern on an enum value (round E1, X13)
                e->pattern = std::make_shared<Pattern>(PatternAt());
                l = std::move(e);
                continue;
            }
            e->type = Type(false);
            if (isIs && Is(Tok::Ident) && !IsWord("as") && Continues()) {  // `x is Circle c`
                e->text = Peek().text;
                e->fieldLines.push_back(Peek().line);
                e->fieldCols.push_back(Peek().column);
                Next();
            }
            l = std::move(e);
        }
        return l;
    }

    // The primitive type names (a multi-word one is one token, MergeTypeWords), and the old names, so `(int)x` still
    // reads as a cast and gets the message that names the new spelling (OS2100).
    static bool IsPrimitiveWord(const std::string& w) {
        static const std::set<std::string> words = {
            "signed char", "short", "int", "long", "unsigned char", "unsigned short", "unsigned int", "unsigned long",
            "float", "double", "bool", "char",
            "i8", "i16", "i32", "i64", "isize", "u8", "u16", "u32", "u64", "usize", "f32", "f64",
            "sbyte", "byte", "uint", "ulong", "ushort"};
        return words.count(w) != 0 || w.find(' ') != std::string::npos;
    }

    ExprP Unary() {
        Deeper deeper(*this);
        deeper.Add();
        const Token& at = Peek();
        // `spawn () => body` (design note 71): the lambda runs on a new thread with copies of what it uses (an `own`
        // lambda); it is okay.thread.RunOwned(lambda) spawned, so the value is its Handle as for `spawn F(args)`.
        if (IsWord("spawn") && Peek(1).type == Tok::LParen && ArrowAfterParens(1)) {
            Token sp = Next();
            ExprP lam = Lambda(Peek(), true);
            ExprP call = NewExpr(ExprKind::Call, sp.line, sp.column);
            ExprP callee = NewExpr(ExprKind::Name, sp.line, sp.column);
            callee->text = "RunOwned";
            callee->qual = "okay.thread";
            call->kids.push_back(std::move(callee));
            call->kids.push_back(std::move(lam));
            call->spawn = true;
            return call;
        }
        // `spawn F(args)`: F runs on a new thread (design note 30). `spawn` is a word only before a name.
        if (IsWord("spawn") && Peek(1).type == Tok::Ident) {
            Token sp = Next();
            ExprP e = Unary();
            if (e->kind != ExprKind::Call) Fail("OS2080", sp.line, sp.column, "`spawn` takes a call of a function: spawn Worker(x)");
            e->spawn = true;
            return e;
        }
        // `try F(args)` (design note 35): the error of the call goes to the enclosing `try` block or up to the caller.
        if (IsWord("try") && (Peek(1).type == Tok::Ident || Peek(1).type == Tok::LParen) && Peek(1).line == at.line) {
            Token tw = Next();
            ExprP e = Unary();
            if ((e->kind != ExprKind::Call && e->kind != ExprKind::Await) || e->spawn || e->parens)
                Fail("OS2089", tw.line, tw.column, "`try` goes before a call of a function that can fail: try F(x)");
            if (e->tryKind == 2)
                Fail("OS2089", tw.line, tw.column, "a call has `try` or `catch`, not both");
            e->tryKind = 1;
            return e;
        }
        // `await t` (design note 73): the result of the task t once it has ended. `await t catch v` gives v on an error
        // (the `catch` the operand read is the await's).
        if (IsWord("await") && Peek(1).line == at.line && Peek(1).type != Tok::Assign &&
            Peek(1).type != Tok::Dot && Peek(1).type != Tok::RParen && Peek(1).type != Tok::Comma) {
            Token aw = Next();
            ExprP e = NewExpr(ExprKind::Await, aw.line, aw.column);
            bool before = awaitOperand_;
            awaitOperand_ = true;
            ExprP operand = Unary();
            awaitOperand_ = before;
            if (operand->tryKind == 2) {
                e->tryKind = 2;
                e->orElse = std::move(operand->orElse);
                operand->tryKind = 0;
            } else if (operand->tryKind == 1) {
                Fail("OS2089", aw.line, aw.column, "`try` goes before `await`: try await t");
            }
            e->kids.push_back(std::move(operand));
            return e;
        }
        if (Is(Tok::Minus) || Is(Tok::Not) || Is(Tok::Star) || Is(Tok::BitAnd) || Is(Tok::BitNot)) {
            Token op = Next();
            ExprP e = NewExpr(ExprKind::Unary, op.line, op.column);
            e->op = op.type == Tok::Minus ? "-" : op.type == Tok::Not ? "!" : op.type == Tok::Star ? "*"
                  : op.type == Tok::BitNot ? "~" : "&";  // `~x`: every bit of a whole number turned around (note 82)
            e->kids.push_back(Unary());
            return e;
        }
        // (long)x: the C-style cast, for the primitive type words only (design note 1.3).
        if (Is(Tok::LParen) && Peek(1).type == Tok::Ident && IsPrimitiveWord(Peek(1).text) &&
            Peek(2).type == Tok::RParen) {
            Next();
            ExprP e = NewExpr(ExprKind::Cast, at.line, at.column);
            e->type = Type();
            Next();
            e->kids.push_back(Unary());
            return e;
        }
        return Postfix(Primary());
    }

    // `lo .. hi` after lo was read (round E6): a range.
    ExprP RangeRest(ExprP lo) {
        const Token& dot = Next();
        Next();
        ExprP r = NewExpr(ExprKind::Range, dot.line, dot.column);
        r->kids.push_back(std::move(lo));
        if (Is(Tok::Assign))
            Fail("OS2011", Peek().line, Peek().column, "`..=` is for `match` patterns; a range to walk is written `a..b` "
                                                       "(b not included): write `a..b + 1`");
        r->kids.push_back(Expression());
        return r;
    }
    // `(T, U) name =` or `(T, U)[] name`: a declaration of a tuple type (round E6); the `)` that closes is followed by a
    // name and then `=`, the statement's end, or `[`.
    bool TupleTypeAhead() const {
        int depth = 0, o = 0;
        bool comma = false;
        for (;; ++o) {
            Tok k = Peek(o).type;
            if (k == Tok::End) return false;
            if (k == Tok::LParen) ++depth;
            else if (k == Tok::RParen) {
                if (--depth == 0) break;
            } else if (k == Tok::Comma) {
                comma = comma || depth == 1;
            } else if (!(k == Tok::Ident || k == Tok::Lt || k == Tok::Gt || k == Tok::LBracket || k == Tok::RBracket ||
                         k == Tok::Number || k == Tok::Question)) {
                return false;  // only type words between the parentheses
            }
        }
        if (!comma) return false;
        ++o;
        if (Peek(o).type == Tok::Question) ++o;
        if (Peek(o).type == Tok::LBracket) return true;
        return Peek(o).type == Tok::Ident && Peek(o).line == Peek().line &&
               (Peek(o + 1).type == Tok::Assign || Peek(o + 1).line != Peek(o).line || Peek(o + 1).type == Tok::RBrace ||
                Peek(o + 1).type == Tok::Semicolon);
    }
    // `..` is two '.' tokens side by side (the lexer has no token for it).
    bool IsRange() const {
        return Peek().type == Tok::Dot && Peek(1).type == Tok::Dot && Peek(1).line == Peek().line &&
               Peek(1).column == Peek().column + 1;
    }

    ExprP Postfix(ExprP e) {
        Deeper chain(*this);
        for (;;) {
            chain.Add();
            if (Is(Tok::LParen) && Continues()) {
                Token open = Next();
                ExprP call = NewExpr(ExprKind::Call, e->line, e->col);
                if (e->kind != ExprKind::Name && e->kind != ExprKind::Field && e->kind != ExprKind::Call &&
                    e->kind != ExprKind::Index && !e->parens)  // the others: a function value (section 29)
                    Fail("OS1002", open.line, open.column, "only a function can be called");
                call->kids.push_back(std::move(e));
                ++depth_;
                if (!Is(Tok::RParen)) {
                    for (;;) {
                        // `name: value` (owner point 8, design note 75): the argument of the parameter `name`
                        if (Is(Tok::Ident) && Peek(1).type == Tok::Colon && Peek().text.find('.') == std::string::npos) {
                            const Token& nm = Next();
                            Next();  // :
                            call->argNames.resize(call->kids.size() - 1);
                            call->argNameLines.resize(call->kids.size() - 1);
                            call->argNameCols.resize(call->kids.size() - 1);
                            call->argNames.push_back(nm.text);
                            call->argNameLines.push_back(nm.line);
                            call->argNameCols.push_back(nm.column);
                        } else if (!call->argNames.empty()) {
                            call->argNames.emplace_back();
                            call->argNameLines.push_back(Peek().line);
                            call->argNameCols.push_back(Peek().column);
                        }
                        // `ref x` lends x to be changed; `own x` gives it away (design note 3.1 rule 3)
                        bool isRef = IsWord("ref") && Peek(1).type != Tok::Comma && Peek(1).type != Tok::RParen;
                        bool isOwn = IsWord("own") && Peek(1).type != Tok::Comma && Peek(1).type != Tok::RParen;
                        if (isRef || isOwn) Next();
                        ExprP arg = Expression();
                        arg->refArg = isRef;
                        arg->ownArg = isOwn;
                        call->kids.push_back(std::move(arg));
                        if (!Is(Tok::Comma)) break;
                        Next();
                    }
                }
                --depth_;
                Expect(Tok::RParen);
                e = std::move(call);
            } else if (Is(Tok::LBracket) && Continues()) {
                Token open = Next();
                ++depth_;
                ExprP lo, hi;
                if (!IsRange()) lo = Expression();
                if (IsRange()) {
                    // a[lo..hi], a[..hi], a[lo..], a[..]: a slice of an array or a slice
                    Next();
                    Next();
                    if (!Is(Tok::RBracket)) hi = Expression();
                    --depth_;
                    Expect(Tok::RBracket);
                    ExprP sl = NewExpr(ExprKind::Slice, open.line, open.column);
                    sl->kids.push_back(std::move(e));
                    sl->kids.push_back(std::move(lo));
                    sl->kids.push_back(std::move(hi));
                    e = std::move(sl);
                    continue;
                }
                --depth_;
                Expect(Tok::RBracket);
                ExprP ix = NewExpr(ExprKind::Index, open.line, open.column);
                ix->kids.push_back(std::move(e));
                ix->kids.push_back(std::move(lo));
                e = std::move(ix);
            } else if (IsWord("catch") && !AtLineStart()) {
                // `F(args) catch value` (design note 35): the value when the call fails
                const Token& cw = Next();
                if ((e->kind != ExprKind::Call && !awaitOperand_) || e->parens)
                    Fail("OS2089", cw.line, cw.column, "`catch` goes after a call of a function that can fail: F(x) catch 0");
                ++depth_;
                if (Is(Tok::Return) || Is(Tok::Break) || Is(Tok::Continue)) {
                    // `F(x) catch return v`, `catch continue`, `catch break` (round E1, X14): the error is dropped and
                    // the code leaves that way
                    const Token& w = Next();
                    ExprP lv = NewExpr(ExprKind::Leave, w.line, w.column);
                    auto st = std::make_shared<Stmt>();
                    st->kind = w.type == Tok::Return ? StmtKind::Return : w.type == Tok::Break ? StmtKind::Break : StmtKind::Continue;
                    st->line = w.line;
                    st->col = w.column;
                    if (w.type != Tok::Return) LeaveName(*st, w.line);
                    if (w.type == Tok::Return && Peek().line == w.line && !Is(Tok::RParen) && !Is(Tok::RBrace) &&
                        !Is(Tok::Comma) && !Is(Tok::Semicolon) && !Is(Tok::End))
                        st->expr = Expression();
                    lv->stmt = std::move(st);
                    e->orElse = std::move(lv);
                } else {
                    e->orElse = Unary();
                }
                --depth_;
                e->tryKind = 2;
                return e;
            } else if (Is(Tok::QuestionDot) && Continues()) {
                // `a?.b`, `a?.M(x)` (round E1, X13): read as `if (a is Has($o)) $o.b else None`, so the rest of the
                // chain runs only when a holds a value
                const Token& q = Next();
                if (!Is(Tok::Ident)) Expected("a field or method name after '?.'");
                const Token& name = Next();
                const std::string hid = "$o" + std::to_string(++hidden_);
                ExprP holder = NewExpr(ExprKind::Name, q.line, q.column);
                holder->text = hid;
                ExprP rest = Postfix(FieldChain(std::move(holder), name.text, name.line, name.column));
                ExprP test = NewExpr(ExprKind::IsType, q.line, q.column);
                test->kids.push_back(std::move(e));
                auto pat = std::make_shared<Pattern>();
                pat->kind = Pattern::Kind::Variant;
                pat->name = "Has";
                pat->hasParens = true;
                pat->line = q.line;
                pat->col = q.column;
                Pattern bind;
                bind.kind = Pattern::Kind::Bind;
                bind.name = hid;
                bind.line = q.line;
                bind.col = q.column;
                pat->subs.push_back(std::move(bind));
                test->pattern = std::move(pat);
                ExprP none = NewExpr(ExprKind::Name, q.line, q.column);
                none->text = "None";
                ExprP ie = NewExpr(ExprKind::IfExpr, q.line, q.column);
                ie->op = "?.";
                ie->kids.push_back(std::move(test));
                ie->kids.push_back(std::move(rest));
                ie->kids.push_back(std::move(none));
                return ie;
            } else if (IsWord("with") && Peek(1).type == Tok::LBrace && Peek(1).line == Peek().line && !AtLineStart() &&
                       StructLitHere(Peek())) {
                // `v with { y = 0.0 }` (round E1, X3): a copy of v with those fields changed
                const Token& w = Next();
                ExprP we = NewExpr(ExprKind::With, w.line, w.column);
                we->kids.push_back(std::move(e));
                Next();  // {
                ++depth_;
                while (!Is(Tok::RBrace)) {
                    we->fieldLines.push_back(Peek().line);
                    we->fieldCols.push_back(Peek().column);
                    we->fieldNames.push_back(ExpectPlainIdent("a field name"));
                    Expect(Tok::Assign);
                    we->kids.push_back(Expression());
                    if (!Is(Tok::Comma)) break;
                    Next();
                }
                --depth_;
                Expect(Tok::RBrace);
                if (we->fieldNames.empty()) Fail("OS1002", w.line, w.column, "`with { }` needs at least one field to change");
                e = std::move(we);
            } else if (Is(Tok::Dot) && Peek(1).type != Tok::Dot) {
                Next();
                if (!Is(Tok::Ident)) Expected("a field name after '.'");
                const Token& name = Next();
                e = FieldChain(std::move(e), name.text, name.line, name.column);
            } else {
                return e;
            }
        }
    }

    // "a.b.c" (one token from the lexer) as field accesses on `base`, each with its own column.
    ExprP FieldChain(ExprP base, const std::string& dotted, int line, int col) {
        Deeper chain(*this);
        std::size_t start = 0;
        while (start <= dotted.size()) {
            std::size_t dot = dotted.find('.', start);
            std::string part = dotted.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
            chain.Add();
            ExprP f = NewExpr(ExprKind::Field, line, col + static_cast<int>(start));
            f->text = part;
            if (base) f->kids.push_back(std::move(base));
            base = std::move(f);
            if (dot == std::string::npos) break;
            start = dot + 1;
        }
        return base;
    }

    ExprP Primary() {
        const Token& at = Peek();
        if (at.type == Tok::At) {  // `@name` / `@name(args)` given to an okay.meta query (round E3)
            ExprP e = NewExpr(ExprKind::AttrRef, at.line, at.column);
            e->attr = OneAttribute();
            return e;
        }
        if (at.type == Tok::If) {  // if (c) a else b as a value (round E1, X6)
            ExprP e = NewExpr(ExprKind::IfExpr, at.line, at.column);
            Next();
            Expect(Tok::LParen);
            ++depth_;
            e->kids.push_back(Expression());
            --depth_;
            Expect(Tok::RParen);
            e->kids.push_back(Expression());
            if (!Is(Tok::Else))
                Fail("OS2103", at.line, at.column,
                     "an `if` that gives a value needs `else` with the value for the other case: if (c) a else b");
            Next();
            e->kids.push_back(Expression());
            return e;
        }
        if (at.type == Tok::Ident && at.text == "match" && Peek(1).type == Tok::LParen) return MatchExpression(at);
        if (at.type == Tok::Ident && at.text == "throw" && Peek(1).line == at.line &&
            (Peek(1).type == Tok::Ident || Peek(1).type == Tok::LParen)) {
            // `throw E.Case` where a value is wanted (round E1, X6): that branch gives no value
            Next();
            ExprP e = NewExpr(ExprKind::Leave, at.line, at.column);
            auto st = std::make_shared<Stmt>();
            st->kind = StmtKind::Throw;
            st->line = at.line;
            st->col = at.column;
            st->expr = Unary();
            e->stmt = std::move(st);
            return e;
        }
        switch (at.type) {
        case Tok::Number: {
            Next();
            if (at.suffix || at.isLong)
                Fail("OS2011", at.line, at.column,
                     "a number suffix is not in the language: the type comes from where the number is used, or write `as`");
            bool isFloat = at.text.find_first_of(".eE") != std::string::npos;
            ExprP e = NewExpr(isFloat ? ExprKind::Float : ExprKind::Int, at.line, at.column);
            e->text = at.text;
            return e;
        }
        case Tok::Char: {  // a character literal: its code point and UTF-8 bytes, read by the lexer
            Next();
            ExprP e = NewExpr(ExprKind::Char, at.line, at.column);
            e->text = at.text;
            e->value = static_cast<__int128>(at.number);
            return e;
        }
        case Tok::String: {
            Next();
            ExprP e = NewExpr(ExprKind::Str, at.line, at.column);
            e->text = at.text;
            return e;
        }
        case Tok::True:
        case Tok::False: {
            Next();
            ExprP e = NewExpr(ExprKind::Bool, at.line, at.column);
            e->boolValue = at.type == Tok::True;
            return e;
        }
        case Tok::LBracket: {
            ExprP e = NewExpr(ExprKind::ArrayLit, at.line, at.column);
            Next();
            ++depth_;
            while (!Is(Tok::RBracket)) {
                e->kids.push_back(Expression());
                if (!Is(Tok::Comma)) break;
                Next();
            }
            --depth_;
            Expect(Tok::RBracket);
            return e;
        }
        case Tok::LBrace: {  // `{k: v, ..}`: a map literal (design note 126), an ArrayLit with op ":" of key, value, ..
            ExprP e = NewExpr(ExprKind::ArrayLit, at.line, at.column);
            e->op = ":";
            Next();
            ++depth_;
            while (!Is(Tok::RBrace)) {
                e->kids.push_back(Expression());
                Expect(Tok::Colon);
                e->kids.push_back(Expression());
                if (!Is(Tok::Comma)) break;
                Next();
            }
            --depth_;
            Expect(Tok::RBrace);
            return e;
        }
        case Tok::LParen: {
            if (!noLambda_ && ArrowAfterParens()) return Lambda(at, false);
            Next();
            ++depth_;
            ExprP e = Expression();
            if (IsRange()) e = RangeRest(std::move(e));  // `(0..n)`: a range, as a query's source (round E6)
            if (Is(Tok::Comma)) {  // `(a, b)`: a tuple (round E6, X18)
                ExprP t = NewExpr(ExprKind::Tuple, at.line, at.column);
                t->kids.push_back(std::move(e));
                while (Is(Tok::Comma)) {
                    Next();
                    t->kids.push_back(Expression());
                }
                e = std::move(t);
            }
            --depth_;
            Expect(Tok::RParen);
            e->parens = true;
            return e;
        }
        case Tok::Ident: {
            CheckLaterStage(at);
            if (at.text == "own" && !noLambda_ && ArrowAfterParens(1)) {  // own (..) => ..: a lambda that keeps copies
                Next();
                return Lambda(Peek(), true);
            }
            Next();
            std::size_t dot = at.text.find('.');
            std::string head = at.text.substr(0, dot);
            if (dot == std::string::npos && structs_.count(head) && Is(Tok::LBrace) && Peek().line == at.line &&
                StructLitHere(at))
                return StructLiteral(at);
            // `lib.Point { x = 1 }`: a struct of another module (its name starts with a capital letter)
            if (dot != std::string::npos && Is(Tok::LBrace) && Peek().line == at.line &&
                std::isupper(static_cast<unsigned char>(at.text[at.text.rfind('.') + 1])) && StructLitHere(at))
                return StructLiteral(at);
            // `Max<long>(..)`, `List<int>()`, `Pair<int, string_view> { .. }`: a generic's type arguments, if what follows the
            // `>` is a call or a struct literal (otherwise `<` was a comparison)
            std::vector<std::unique_ptr<TypeRef>> targs;
            if (Is(Tok::Lt) && Peek().line == at.line) {
                std::size_t savePos = pos_;
                int saveDepth = depth_;
                bool ok = true;
                try {
                    TypeArgs(targs);
                } catch (const CompileError&) {
                    ok = false;
                }
                bool lit = ok && Is(Tok::LBrace) && Peek().line == at.line && dot == std::string::npos && structs_.count(head) &&
                           StructLitHere(at);
                bool member = ok && Is(Tok::Dot) && Peek(1).type == Tok::Ident && types_.count(head);  // `Maybe<long>.Nothing`
                // `Twice<long>` as a value (design note 151): what follows the `>` ends the expression (`a < b > )`
                // means nothing as two comparisons)
                bool value = ok && !types_.count(head) && !targs.empty() &&
                             (Is(Tok::RParen) || Is(Tok::Comma) || Is(Tok::RBracket) || Is(Tok::Semicolon) ||
                              Is(Tok::RBrace) || Is(Tok::End) || Is(Tok::Eq) || Is(Tok::Ne) || Peek().line != at.line);
                if (!ok || !(Is(Tok::LParen) || lit || member || value)) {
                    pos_ = savePos;
                    depth_ = saveDepth;
                    targs.clear();
                } else if (lit) {
                    ExprP e = StructLiteral(at);
                    e->typeArgs = std::move(targs);
                    return e;
                }
            }
            ExprP e = NewExpr(ExprKind::Name, at.line, at.column);
            e->text = head;
            if (const std::string* hidden = LocalConstArray(head)) e->text = *hidden;   // design note 155
            if (dot != std::string::npos) {
                ExprP f = FieldChain(std::move(e), at.text.substr(dot + 1), at.line, at.column + static_cast<int>(dot) + 1);
                f->typeArgs = std::move(targs);
                return f;
            }
            e->typeArgs = std::move(targs);
            return e;
        }
        case Tok::InterpString:
            Next();
            return Interpolation(at);
        default:
            Expected("an expression");
        }
    }

    // $"frame {i} hp={hp:+}" and $"""...""" (round E5, X7; design note 69): literal text and holes, each hole one
    // expression and maybe format marks after a ':'. The inner text is read again from the source (escapes as in a
    // string; none in $"""...""") and split by the shared splitter (okayscript/src/Lexer.cpp, SplitInterpolation),
    // so the script parser and this one read holes the same way. Each hole is lexed and parsed on its own, its tokens
    // placed at its line and column in the file.
    ExprP Interpolation(const Token& at) {
        ExprP e = NewExpr(ExprKind::Interp, at.line, at.column);
        std::string raw;                       // the inner text as written
        std::vector<std::pair<int, int>> pos;  // the line and column of each byte of raw
        bool triple = false;
        std::size_t o = std::string::npos;
        if (src_ && at.line >= 1 && static_cast<std::size_t>(at.line) <= lineStart_.size())
            o = lineStart_[static_cast<std::size_t>(at.line) - 1] + static_cast<std::size_t>(at.column - 1);
        if (o == std::string::npos || o + 1 >= src_->size() || (*src_)[o] != '$') {
            raw = at.text;  // no source (the language server's partial text): the token's text as it is
            for (std::size_t i = 0; i < raw.size(); ++i) pos.push_back({at.line, at.column + 2 + static_cast<int>(i)});
            triple = true;  // no escapes left to read
        } else {
            const std::string& src = *src_;
            int line = at.line, col = at.column + 2;
            std::size_t j = o + 2;
            auto take = [&]() {
                raw += src[j];
                pos.push_back({line, col});
                if (src[j] == '\n') {
                    ++line;
                    col = 1;
                } else if (src[j] != '\r') {
                    ++col;
                }
                ++j;
            };
            if (j + 1 < src.size() && src[j] == '"' && src[j + 1] == '"') {  // $"""...""": no escapes, many lines
                triple = true;
                j += 2;
                col += 2;
                if (j + 1 < src.size() && src[j] == '\r' && src[j + 1] == '\n') { j += 2; ++line; col = 1; }
                else if (j < src.size() && src[j] == '\n') { ++j; ++line; col = 1; }
                while (j + 2 < src.size() && !(src[j] == '"' && src[j + 1] == '"' && src[j + 2] == '"')) {
                    if (src[j] == '\r') { ++j; continue; }
                    take();
                }
            } else {
                int hole = 0;  // the lexer's own walk (Lexer::InterpString), keeping the bytes as written
                while (j < src.size() && (hole > 0 || src[j] != '"')) {
                    if (src[j] == '\n' && hole > 0) break;
                    if (hole > 0 && src[j] == '"') {
                        take();
                        while (j < src.size() && src[j] != '"' && src[j] != '\n') {
                            if (src[j] == '\\') take();
                            if (j < src.size()) take();
                        }
                        if (j < src.size()) take();
                        continue;
                    }
                    if (src[j] == '{') {
                        if (hole == 0 && j + 1 < src.size() && src[j + 1] == '{') { take(); take(); continue; }
                        ++hole;
                    } else if (src[j] == '}' && hole > 0) {
                        --hole;
                    }
                    if (src[j] == '\\' && j + 1 < src.size()) take();
                    take();
                }
            }
        }
        auto where = [&](std::size_t i) { return i < pos.size() ? pos[i] : std::make_pair(at.line, at.column); };
        std::string text;
        for (InterpPiece& piece : SplitInterpolation(raw, !triple)) {
            if (!piece.hole) {
                if (triple) {
                    text += piece.text;
                    continue;
                }
                for (std::size_t i = 0; i < piece.text.size();) {
                    if (piece.text[i] != '\\') {
                        text += piece.text[i++];
                        continue;
                    }
                    std::uint32_t cp = 0;
                    std::size_t start = i;
                    bool raw = false;
                    std::string err = ReadEscape(piece.text, i, cp, "string", &raw);
                    if (!err.empty()) {
                        auto p = where(piece.at + start);
                        if (piece.text.compare(start, 2, "\\{") == 0 || piece.text.compare(start, 2, "\\}") == 0)
                            err = "write `{{` or `}}` for a brace in an interpolated string, not a backslash";
                        Fail("OS1001", p.first, p.second, err);
                    }
                    text += raw ? std::string(1, static_cast<char>(cp)) : okayscript::detail::Utf8Encode(cp);
                }
                continue;
            }
            auto hp = where(piece.at > 0 ? piece.at - 1 : 0);  // the `{`
            if (!piece.closed) Fail("OS2151", hp.first, hp.second, "this `{` starts a hole with no `}`: close it, or write `{{` for a brace");
            if (piece.text.find_first_not_of(" \t\r\n") == std::string::npos)
                Fail("OS2151", hp.first, hp.second, "an empty hole `{}`: write the value between the braces, or `{{` and `}}` for braces");
            std::vector<Token> toks;
            try {
                toks = Lex(piece.text);
            } catch (const CompileError& err) {
                auto p = where(piece.at + Offset(piece.text, err.line, err.col));
                throw CompileError(err.code, p.first, p.second, err.what());
            }
            MergeTypeWords(toks);
            for (Token& tk : toks) {
                auto p = where(piece.at + Offset(piece.text, tk.line, tk.column));
                tk.line = p.first;
                tk.column = p.second;
            }
            Parser sub(toks, build_);
            sub.structs_ = structs_;
            sub.types_ = types_;
            sub.nest_ = nest_;
            sub.depth_ = 1;  // inside the braces: a line break does not end the value
            ExprP x = sub.Expression();
            if (!sub.Is(Tok::End))
                Fail("OS2151", sub.Peek().line, sub.Peek().column, "a hole holds one value: `" + sub.Peek().text + "` is more after it");
            FormatMarks m;
            if (piece.hasMarks) {
                std::string why = ReadFormatMarks(piece.marks, m);
                auto mp = where(piece.at + piece.text.size() + 1);
                if (!why.empty()) Fail("OS2151", mp.first, mp.second, why);
            }
            e->fieldNames.push_back(text);
            text.clear();
            e->kids.push_back(std::move(x));
            e->marks.push_back(m);
        }
        e->fieldNames.push_back(text);
        return e;
    }
    // The byte offset of line `line`, column `col` (both from 1) in `text`.
    static std::size_t Offset(const std::string& text, int line, int col) {
        std::size_t o = 0;
        for (int l = 1; l < line && o < text.size(); ++o)
            if (text[o] == '\n') ++l;
        return o + static_cast<std::size_t>(col > 0 ? col - 1 : 0);
    }

    // (T a, U b) => expr, (a, b) => { statements }, () => expr: a lambda (design note 2.1, section 29). A parameter's
    // type may be left out where the lambda goes to a known function type. An expression body is a `return` of it
    // (marked with op "=>": the checker makes it a plain statement when the result is void).
    ExprP Lambda(const Token& at, bool owning) {
        ExprP e = NewExpr(ExprKind::Lambda, at.line, at.column);
        auto d = std::make_shared<FuncDecl>();
        d->name = "lambda";
        d->line = at.line;
        d->col = at.column;
        Expect(Tok::LParen);
        ++depth_;
        while (!Is(Tok::RParen)) {
            Param p;
            p.line = Peek().line;
            p.col = Peek().column;
            if (IsWord("ref") || IsWord("own"))
                Fail("OS2048", p.line, p.col, "a lambda's parameters are read only (no `ref` or `own`)");
            if (!(Is(Tok::Ident) && (Peek(1).type == Tok::Comma || Peek(1).type == Tok::RParen))) p.type = Type();
            p.line = Peek().line;
            p.col = Peek().column;
            p.name = ExpectPlainIdent("a parameter name");
            d->params.push_back(std::move(p));
            if (!Is(Tok::Comma)) break;
            Next();
        }
        --depth_;
        Expect(Tok::RParen);
        if (!Is(Tok::Arrow)) Expected("'=>'");
        Next();
        bool savedArm = inArm_;
        inArm_ = false;
        if (Is(Tok::LBrace)) {
            d->body = Block();
        } else {
            d->body = NewStmt(StmtKind::Block, Peek());
            StmtP r = NewStmt(StmtKind::Return, Peek());
            r->op = "=>";
            r->expr = Expression();
            d->body->body.push_back(std::move(r));
        }
        inArm_ = savedArm;
        e->lambda = std::move(d);
        e->owning = owning;
        return e;
    }

    ExprP StructLiteral(const Token& name) {
        ExprP e = NewExpr(ExprKind::StructLit, name.line, name.column);
        e->text = name.text;
        Next();  // {
        ++depth_;
        while (!Is(Tok::RBrace)) {
            e->fieldLines.push_back(Peek().line);
            e->fieldCols.push_back(Peek().column);
            e->fieldNames.push_back(ExpectPlainIdent("a field name"));
            Expect(Tok::Assign);
            e->kids.push_back(Expression());
            if (!Is(Tok::Comma)) break;
            Next();
        }
        --depth_;
        Expect(Tok::RBrace);
        return e;
    }
};

std::vector<Token> Lex(const std::string& source) {
    try {
        // The shared lexer reads every number, escape and character literal (one reading with the script VM:
        // LANGUAGE_COMPLETENESS U-2, U-3).
        Lexer lx(source, true);  // attributes (`@packed`, round E3)
        return lx.Scan();
    } catch (const ScriptError& e) {
        Fail("OS1001", e.line, e.column, e.what());
    }
}

}  // namespace

std::vector<Token> LexModule(const std::string& source) { return Lex(source); }

// The C++-style type names of more than one word (`signed char`, `unsigned char`, `unsigned short`, `unsigned int`,
// `unsigned long`) become one name token, "unsigned int", so they are one type everywhere a type can be written:
// declarations, parameters, generics, arrays, `ptr<..>`, casts and function types. The words must stand side by side on
// one line. Other runs of these words (`long long`, `short int`, `long double`, `signed int`, `unsigned unsigned`)
// become one token too, so the checker can refuse them with a message that names what to write (OS2100); `signed` or
// `unsigned` alone stays a word of its own and is refused there as well.
void MergeTypeWords(std::vector<Token>& toks) {
    auto first = [](const std::string& w) { return w == "signed" || w == "unsigned" || w == "long" || w == "short"; };
    auto next = [](const std::string& w) {
        return w == "char" || w == "short" || w == "int" || w == "long" || w == "double" || w == "float" ||
               w == "signed" || w == "unsigned";
    };
    std::vector<Token> out;
    out.reserve(toks.size());
    for (std::size_t i = 0; i < toks.size(); ++i) {
        Token tk = toks[i];
        if (tk.type == Tok::Ident && first(tk.text)) {
            while (i + 1 < toks.size() && toks[i + 1].type == Tok::Ident && toks[i + 1].line == tk.line &&
                   next(toks[i + 1].text)) {
                tk.text += " " + toks[i + 1].text;
                ++i;
            }
        }
        out.push_back(std::move(tk));
    }
    toks.swap(out);
}

ModuleFile ParseModule(const std::string& source, const std::string& path, const BuildConstants& build, FileRole role,
                       const std::string& importedAs, std::vector<CompileError>* more) {
    std::vector<Token> toks = Lex(source);
    MergeTypeWords(toks);
    Parser p(toks, build);
    p.SetSource(&source);
    p.SetErrors(more);
    return p.File(path, role, importedAs);
}

// A hole's format marks (ModuleAst.hpp, FormatMarks): [x|X][+][0][width][.N], our own short set (round E5).
std::string ReadFormatMarks(const std::string& text, FormatMarks& out) {
    const std::string kSet = "the format marks are, in this order: x or X (hex), + (a sign on positive numbers too), 0 "
                             "(fill with zeros), a width, .N (digits after the point): `{v:x16}`, `{v:+08}`, `{v:.3}`";
    std::size_t i = 0;
    auto number = [&](int most, const char* what, int& into) -> std::string {
        std::size_t start = i;
        long v = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            v = v * 10 + (text[i] - '0');
            if (v > most) return std::string(what) + " is at most " + std::to_string(most);
            ++i;
        }
        if (i == start) return "";
        into = static_cast<int>(v);
        return "";
    };
    if (text.empty()) return "nothing after the ':': " + kSet;
    if (i < text.size() && (text[i] == 'x' || text[i] == 'X')) out.hex = text[i++];
    if (i < text.size() && text[i] == '+') {
        if (out.hex) return "hex has no sign (`+`): it writes the bits of the number";
        out.plus = true;
        ++i;
    }
    if (i < text.size() && text[i] == '0') {
        if (out.hex) return "hex is always filled with zeros to its width: leave the `0` out (`x16`)";
        out.zero = true;
        ++i;
    }
    std::string why = number(255, "a width", out.width);
    if (!why.empty()) return why;
    if (out.zero && out.width == 0) return "`0` fills to a width: write the width after it (`08`)";
    if (i < text.size() && text[i] == '.') {
        if (out.hex) return "hex has no digits after a point (`.N` is for float and double)";
        ++i;
        int d = -1;
        why = number(30, "the digits after the point", d);
        if (!why.empty()) return why;
        if (d < 0) return "`.` needs the number of digits after the point (`.3`)";
        out.decimals = d;
    }
    if (i != text.size()) return "`" + text + "` is not a format: " + kSet;
    return "";
}

bool IsModuleSource(const std::string& source) {
    try {
        std::vector<Token> toks = Lex(source);
        return toks.size() >= 2 && toks[0].type == Tok::Ident && toks[0].text == "module" &&
               toks[1].type == Tok::Ident && toks[1].line == toks[0].line;
    } catch (const CompileError&) {
        return false;
    }
}

}  // namespace native
}  // namespace okayscript
