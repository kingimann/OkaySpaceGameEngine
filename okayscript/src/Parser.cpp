// The OkayScript parser (recursive descent, one function per precedence level). Moved from the engine's
// OkayScriptVM.cpp (written for this project); changes: statement and call lines for runtime errors, lines inside
// interpolated strings, declaration words stop at the end of their line, top-level statement words are not functions.
#include "okayscript/Parser.hpp"
#include "okayscript/Bytecode.hpp"
#include "okayscript/Environment.hpp"
#include "okayscript/Error.hpp"
#include "okayscript/Lexer.hpp"
#include "okayscript/TypeNames.hpp"             // QueryViewStep, QueryResultStep: the query steps (design note 231)
#include "okayscript/detail/Text.hpp"           // IsNativeMarks: a hole's marks, as the native compiler reads them
#include "okayscript/detail/TypedNumbers.hpp"   // TypedNumbersOn: block scopes and names are checked in the typed model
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
#include <utility>

namespace okayscript {

namespace {
std::atomic<int> g_nextLambda{1};   // lambda ids are unique across every program in the process
} // namespace

int NextLambdaId(int count) { return g_nextLambda.fetch_add(count); }

class ParserImpl {
    friend class Parser;
    /// What the reader knows of a value's type (design notes 146, 190; KnownType).
    struct KnownTy {
        unsigned char kind = 0;   // the exact type (a VarKind), 0 when not known
        std::string cls, opt;     // a class or struct of the file; "Optional<T>" for a `T?`
        bool wholeLit = false;    // a whole literal: it takes the type it meets
        bool floatLit = false;    // a literal with a fraction or an exponent (a double that fits a float too)
        bool textLit = false;     // a text literal: natively a string_view
        std::string en;           // a case of this enum of the file (design note 193)
        bool owned = false;       // a field declared `string` (not a string_view; design note 227)
        bool dyn = false;         // a `dynamic` (okay.dynamic's value; design note 241)
        int coll = 0;             // declared a List (1) or a Map (2) of okay.collections (design note 241)
    };
public:
    explicit ParserImpl(std::vector<Token> toks) : m_toks(std::move(toks)) {
        if (m_toks.empty() || m_toks.back().type != Tok::End) m_toks.push_back(Token{Tok::End, "", 0, 0});
        for (int i = 0; i < 4; ++i) m_toks.push_back(m_toks.back());   // look-ahead padding past End
        try {
            ExpandTypeAliases();
            ExpandExtends();
        } catch (const ScriptError& e) {   // thrown where the program is parsed, as any other mistake
            m_aliasError = std::make_unique<ScriptError>(e);
        }
        m_scoped = detail::TypedNumbersOn();   // design note 144
        ExpandCollectionsAlias();   // design note 242
        m_importedModule = ParsingImportedModule();   // design note 237
        ScanEnums(); ScanInterfaces(); ScanUserClasses(); ScanGenerics();
        for (std::size_t i = 0; i + 1 < m_toks.size(); ++i)
            if (m_toks[i].type == Tok::Function && m_toks[i + 1].type == Tok::Ident) m_fnNames.insert(m_toks[i + 1].text);
        ScanDeclaredTypes();
    }
    // `import okay.collections` (as `c`): the collections are the prelude's in a script, so `collections.List<T>` and
    // `c.Deque<T>()` are read as `List<T>` and `Deque<T>()` (design note 242). Only names okay.collections exports.
    void ExpandCollectionsAlias() {
        if (!m_scoped) return;
        std::string alias;
        for (std::size_t i = 0; i + 1 < m_toks.size(); ++i)
            if (m_toks[i].type == Tok::Ident && m_toks[i].text == "import" && m_toks[i + 1].type == Tok::Ident &&
                m_toks[i + 1].text == "okay.collections")
                alias = m_toks[i + 2].type == Tok::Ident && m_toks[i + 2].text == "as" && m_toks[i + 3].type == Tok::Ident
                            ? m_toks[i + 3].text : std::string("collections");
        if (alias.empty()) return;
        static const std::set<std::string> kNames = {"BinarySearch", "BinarySearchBy", "Deque", "List", "ListOf",
            "LowerBound", "LowerBoundBy", "Map", "PriorityQueue", "PriorityQueueBy", "Set", "SortedMap", "SortedSet",
            "SwapItems", "UpperBound", "UpperBoundBy"};
        const std::string prefix = alias + ".";
        for (Token& t : m_toks) {
            if (t.type != Tok::Ident || t.text.size() <= prefix.size() || t.text.compare(0, prefix.size(), prefix) != 0) continue;
            const std::string rest = t.text.substr(prefix.size());
            if (!kNames.count(rest.substr(0, rest.find('.')))) continue;
            t.text = rest;
            t.column += (int)prefix.size();
        }
    }
    // ---- What the file declares, read before the program (design note 190): each function's and method's result
    // type and each class's and struct's field types, so the reader knows the type of a call or a field wherever it is
    // written (a function may come after its calls, a class after its uses). Only with the typed number model on.
    void ScanDeclaredTypes() {
        if (!m_scoped) return;
        const std::size_t keepPos = m_pos;
        const unsigned char keepNext = m_nextResult;
        std::vector<std::pair<std::string, int>> classes;   // (name, the depth of its body), innermost last
        std::size_t classBrace = 0;
        std::string pending;
        int depth = 0;
        for (std::size_t i = 0; i + 2 < m_toks.size() && m_toks[i].type != Tok::End; ++i) {
            const Token& t = m_toks[i];
            if (t.type == Tok::LBrace) {
                ++depth;
                if (i == classBrace && !pending.empty()) { classes.push_back({pending, depth}); pending.clear(); }
                continue;
            }
            if (t.type == Tok::RBrace) {
                if (!classes.empty() && classes.back().second == depth) classes.pop_back();
                --depth;
                continue;
            }
            if (t.type == Tok::Ident && t.text == "enum" && m_toks[i + 1].type == Tok::Ident) {
                // `Case(from E e)`: an error E passed on as this enum's case (typed errors, S-99)
                ForEachBodyToken(i + 2, [&](std::size_t q) {
                    if (m_toks[q].type == Tok::Ident && m_toks[q].text == "from" && m_toks[q + 1].type == Tok::Ident &&
                        m_toks[q - 1].type == Tok::LParen)
                        m_enumFrom[m_toks[i + 1].text].insert(m_toks[q + 1].text),
                        m_fromCase[m_toks[i + 1].text][m_toks[q + 1].text] = m_toks[q - 2].text;
                });
            }
            if (t.type == Tok::Ident && (t.text == "class" || t.text == "struct") && m_toks[i + 1].type == Tok::Ident &&
                m_userClasses.count(m_toks[i + 1].text)) {
                std::size_t j = SkipTypeSuffix(i + 2);
                if (m_toks[j].type == Tok::Colon && m_toks[j + 1].type == Tok::Ident) {
                    m_classBase[m_toks[i + 1].text] = m_toks[j + 1].text;
                    j = SkipTypeSuffix(j + 2);
                }
                if (m_toks[j].type == Tok::LBrace) { classBrace = j; pending = m_toks[i + 1].text; }
                continue;
            }
            const bool inClass = !classes.empty() && classes.back().second == depth;
            if (depth != 0 && !inClass) continue;
            const std::string owner = inClass ? classes.back().first : std::string();
            if (t.type == Tok::Function && m_toks[i + 1].type == Tok::Ident && m_toks[i + 2].type == Tok::LParen) {
                std::size_t k = i + 2;
                for (int parens = 0; m_toks[k].type != Tok::End; ++k) {
                    if (m_toks[k].type == Tok::LParen) ++parens;
                    else if (m_toks[k].type == Tok::RParen && --parens == 0) break;
                }
                if (owner.empty()) {   // `own T x` parameters: a call moves its argument there (design note 192)
                    std::vector<unsigned char> own;
                    bool start = true;
                    for (std::size_t q = i + 3, depthP = 0; q < k; ++q) {
                        const Tok qt = m_toks[q].type;
                        if (qt == Tok::LParen || qt == Tok::Lt || qt == Tok::LBracket) ++depthP;
                        else if ((qt == Tok::RParen || qt == Tok::Gt || qt == Tok::RBracket) && depthP > 0) --depthP;
                        else if (qt == Tok::Comma && depthP == 0) { start = true; continue; }
                        if (!start) continue;
                        start = false;
                        const bool moves = qt == Tok::Ident && m_toks[q].text == "own" && m_toks[q + 1].type == Tok::Ident &&
                                           TypeKind(m_toks[q + 1].text) == KAny;   // a number, bool or char is copied
                        own.push_back(moves ? 1 : 0);
                    }
                    if (std::find(own.begin(), own.end(), 1) != own.end()) m_ownParams.emplace(m_toks[i + 1].text, own);
                }
                {
                    // slice parameters (design note 210): `T[] xs` may change its items, so a constant array is not given
                    // to one; `const T[] xs` only reads them. Kept: the item type's words of each plain `T[]`, "" else.
                    std::vector<std::string> slices;
                    std::vector<unsigned char> views;   // any slice parameter, `T[]` or `const T[]` (design note 212)
                    std::size_t segStart = i + 3;
                    // a method's `this` / `ref this` is no argument
                    if (!owner.empty()) {
                        std::size_t q0 = i + 3;
                        if (m_toks[q0].type == Tok::Ident && m_toks[q0].text == "ref") ++q0;
                        if (m_toks[q0].type == Tok::Ident && m_toks[q0].text == "this" &&
                            (m_toks[q0 + 1].type == Tok::Comma || m_toks[q0 + 1].type == Tok::RParen))
                            segStart = m_toks[q0 + 1].type == Tok::Comma ? q0 + 2 : k;
                    }
                    for (std::size_t q = segStart, depthP = 0; q <= k && segStart < k; ++q) {
                        const Tok qt = m_toks[q].type;
                        const bool end = q == k || (qt == Tok::Comma && depthP == 0);
                        if (!end) {
                            if (qt == Tok::LParen || qt == Tok::Lt || qt == Tok::LBracket) ++depthP;
                            else if ((qt == Tok::RParen || qt == Tok::Gt || qt == Tok::RBracket) && depthP > 0) --depthP;
                            continue;
                        }
                        std::string plain;
                        std::size_t from = segStart;
                        while (from < q && m_toks[from].type == Tok::Ident && (m_toks[from].text == "ref" || m_toks[from].text == "own")) ++from;
                        const bool readOnly = m_toks[from].type == Tok::Ident && m_toks[from].text == "const";
                        for (std::size_t w = from; !readOnly && w + 3 < q; ++w)
                            if (m_toks[w].type == Tok::Ident && m_toks[w + 1].type == Tok::LBracket &&
                                m_toks[w + 2].type == Tok::RBracket && m_toks[w + 3].type == Tok::Ident) {
                                plain = Spell(from, w + 1);
                                break;
                            }
                        slices.push_back(plain);
                        bool view = false;
                        for (std::size_t w = from; w + 3 < q + 1 && !view; ++w)
                            view = m_toks[w].type == Tok::Ident && m_toks[w + 1].type == Tok::LBracket &&
                                   m_toks[w + 2].type == Tok::RBracket && m_toks[w + 3].type == Tok::Ident;
                        views.push_back(view ? 1 : 0);
                        segStart = q + 1;
                    }
                    const std::string key = owner.empty() ? m_toks[i + 1].text : owner + "." + m_toks[i + 1].text;
                    for (const std::string& sl : slices)
                        if (!sl.empty() && owner.empty()) { m_sliceParams.emplace(key, slices); break; }
                    if (std::find(views.begin(), views.end(), 1) != views.end()) m_viewParams.emplace(key, views);
                }
                ++k;
                {   // typed errors (S-99): which of the file's functions say `throws E`, which have no result
                    const std::string& fname = m_toks[i + 1].text;
                    bool isAsync = false;   // an async function's call gives its task and cannot fail (the `await` can)
                    for (std::size_t q = i; q > 0 && m_toks[q - 1].line == t.line && m_toks[q - 1].type == Tok::Ident; --q)
                        isAsync = isAsync || m_toks[q - 1].text == "async";
                    if (!isAsync) m_fileFns[owner].insert(fname);
                    if (m_toks[k].type != Tok::ResultArrow) m_voidFns[owner].insert(fname);
                    for (std::size_t q = k; m_toks[q].type != Tok::End && m_toks[q].type != Tok::LBrace &&
                                            m_toks[q].line == m_toks[k - 1].line; ++q)
                        if (m_toks[q].type == Tok::Ident && m_toks[q].text == "throws" && m_toks[q + 1].type == Tok::Ident) {
                            if (!isAsync) m_throwTypes[owner][fname] = m_toks[q + 1].text;
                            break;
                        }
                }
                if (m_toks[k].type != Tok::ResultArrow || m_toks[k + 1].line != m_toks[k].line) continue;
                KnownTy r;
                m_pos = k + 1;
                m_nextResult = 0;
                try {
                    const std::size_t typeTok = m_pos;
                    r.kind = ParseResultType(m_toks[k]);
                    if (m_nextResult && m_nextResult != kDynamicValue) r.opt = "Optional<" + Spell(typeTok, m_pos - 1) + ">";
                    else if (m_nextResult == kDynamicValue) r.dyn = true;   // `-> dynamic` (design note 241)
                    else if (m_pos == typeTok + 1 && m_userClasses.count(m_toks[typeTok].text)) r.cls = m_toks[typeTok].text;
                } catch (const std::exception&) {
                    r = KnownTy();
                }
                m_resultTypes[owner].emplace(m_toks[i + 1].text, r);
                continue;
            }
            // a field: `[modifiers] type name [= value]` at the start of a line (or after `;`) in a class's body
            if (!inClass) continue;
            const Tok before = m_toks[i - 1].type;
            const bool lineStart = m_toks[i - 1].line != t.line || before == Tok::Semicolon || before == Tok::LBrace ||
                                   before == Tok::RBrace;
            if (t.type == Tok::Var && m_toks[i + 1].type == Tok::Ident) {   // `var hp = 3`: its name, type not known
                m_fieldTypes[owner].emplace(m_toks[i + 1].text, KnownTy());
                continue;
            }
            if (t.type != Tok::Ident || !lineStart) continue;
            for (std::size_t q = i; m_toks[q].line == t.line && m_toks[q].type == Tok::Ident; ++q)   // `const T[] items`
                if (m_toks[q].text == "const" && m_toks[q + 1].type == Tok::Ident && m_toks[q + 2].type == Tok::LBracket &&
                    m_toks[q + 3].type == Tok::RBracket && m_toks[q + 4].type == Tok::Ident && m_toks[q + 4].line == t.line) {
                    m_roFields[owner][m_toks[q + 4].text] = m_toks[q + 1].text;
                    break;
                }
            m_pos = i;
            if (!IsTypedVarDeclAhead()) continue;
            const unsigned char flags = DeclKindAhead();
            if (flags & KStatic) continue;
            std::vector<std::size_t> run;
            for (std::size_t w = i; m_toks[w].type == Tok::Ident && m_toks[w].line == t.line; w = SkipTypeSuffix(w + 1)) run.push_back(w);
            if (run.size() < 2) continue;
            KnownTy f;
            if (OptionalKindAhead()) f.opt = OptionalTypeAhead();
            else f.kind = (unsigned char)(flags & 0x0F);
            const std::size_t typeTok = run[run.size() - 2];
            if (SkipTypeSuffix(typeTok + 1) == typeTok + 1 && m_userClasses.count(m_toks[typeTok].text)) f.cls = m_toks[typeTok].text;
            f.owned = m_toks[typeTok].text == "string" && SkipTypeSuffix(typeTok + 1) == typeTok + 1;
            f.dyn = m_toks[typeTok].text == "dynamic" && SkipTypeSuffix(typeTok + 1) == typeTok + 1;
            m_fieldTypes[owner].emplace(m_toks[run.back()].text, f);
        }
        m_pos = keepPos;
        m_nextResult = keepNext;
        m_resultTupleNext.clear();   // read for the scan only (design note 218)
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
    // ---- `extend Name [: I, J] { methods }` (T-49, design note 213), as natively for a struct or class of this file:
    // its methods join the type's own (a method written twice is refused by the type's reader, as natively), and its
    // interfaces join the type's list. Done on the tokens before anything reads the file, like type aliases, so every
    // line and column stays where it was written. `extend` of a type of another module or of the language's (List<T>,
    // long) is not in the script VM yet and is refused with its place.
    void ExpandExtends() {
        struct Ext { std::string name; std::vector<Token> ifaces; std::vector<Token> body; std::size_t from, to; };
        std::vector<Ext> exts;
        int depth = 0;
        for (std::size_t i = 0; i + 2 < m_toks.size() && m_toks[i].type != Tok::End; ++i) {
            const Token& t = m_toks[i];
            if (t.type == Tok::LBrace) ++depth;
            if (t.type == Tok::RBrace) --depth;
            if (depth != 0 || t.type != Tok::Ident || t.text != "extend" || m_toks[i + 1].type != Tok::Ident ||
                m_toks[i + 1].line != t.line || (i > 0 && m_toks[i - 1].line == t.line))
                continue;
            std::size_t j = i + 2;
            const Tok after = m_toks[j].type;
            if (after != Tok::Colon && after != Tok::LBrace && after != Tok::Lt) continue;   // `extend = 3`: a name
            Ext e;
            e.name = m_toks[i + 1].text;
            e.from = i;
            if (after == Tok::Lt)
                throw ScriptError("`extend " + e.name + "<..>`: a generic type is not extended in the script VM yet; write "
                                  "the methods in the type itself", t.line, t.column);
            if (after == Tok::Colon) {
                for (++j; m_toks[j].type != Tok::LBrace && m_toks[j].type != Tok::End; ++j) e.ifaces.push_back(m_toks[j]);
            }
            if (m_toks[j].type != Tok::LBrace) continue;
            int d = 0;
            std::size_t k = j;
            for (; m_toks[k].type != Tok::End; ++k) {
                if (m_toks[k].type == Tok::LBrace) ++d;
                else if (m_toks[k].type == Tok::RBrace && --d == 0) break;
            }
            if (m_toks[k].type == Tok::End) continue;
            e.body.assign(m_toks.begin() + (long)j + 1, m_toks.begin() + (long)k);
            e.to = k + 1;
            exts.push_back(std::move(e));
            i = k;
        }
        if (exts.empty()) return;
        // the file's structs and classes: where each one's `{` and closing `}` are
        struct Decl { std::size_t open = 0, close = 0; bool hasList = false; };
        std::map<std::string, Decl> decls;
        for (std::size_t i = 0; i + 2 < m_toks.size() && m_toks[i].type != Tok::End; ++i) {
            if (!(m_toks[i].type == Tok::Ident && (m_toks[i].text == "struct" || m_toks[i].text == "class") &&
                  m_toks[i + 1].type == Tok::Ident))
                continue;
            std::size_t j = i + 2;
            Decl d;
            if (m_toks[j].type == Tok::Lt) continue;   // a generic one: not extended here
            if (m_toks[j].type == Tok::Colon) d.hasList = true;
            while (m_toks[j].type != Tok::LBrace && m_toks[j].type != Tok::End && m_toks[j].line == m_toks[i].line) ++j;
            if (m_toks[j].type != Tok::LBrace) continue;
            d.open = j;
            int dd = 0;
            std::size_t k = j;
            for (; m_toks[k].type != Tok::End; ++k) {
                if (m_toks[k].type == Tok::LBrace) ++dd;
                else if (m_toks[k].type == Tok::RBrace && --dd == 0) break;
            }
            d.close = k;
            decls.emplace(m_toks[i + 1].text, d);
        }
        std::map<std::size_t, std::vector<Token>> before;   // tokens put in before index i
        std::vector<char> dropped(m_toks.size(), 0);
        for (Ext& e : exts) {
            auto d = decls.find(e.name);
            if (d == decls.end())
                throw ScriptError("`extend " + e.name + "`: the script VM extends only a struct or class of this file (not one "
                                  "of another module or a type of the language yet)", m_toks[e.from].line, m_toks[e.from].column);
            for (std::size_t q = e.from; q < e.to; ++q) dropped[q] = 1;
            if (!e.ifaces.empty()) {
                Token sep = e.ifaces.front();
                sep.type = d->second.hasList ? Tok::Comma : Tok::Colon;
                sep.text = d->second.hasList ? "," : ":";
                std::vector<Token>& at = before[d->second.open];
                at.push_back(sep);
                at.insert(at.end(), e.ifaces.begin(), e.ifaces.end());
                d->second.hasList = true;
            }
            std::vector<Token>& body = before[d->second.close];
            body.insert(body.end(), e.body.begin(), e.body.end());
        }
        std::vector<Token> out;
        out.reserve(m_toks.size());
        for (std::size_t i = 0; i < m_toks.size(); ++i) {
            auto b = before.find(i);
            if (b != before.end()) out.insert(out.end(), b->second.begin(), b->second.end());
            if (!dropped[i]) out.push_back(m_toks[i]);
        }
        m_toks = std::move(out);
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
    // `enum Color { Red, Green = 5 }` and `enum Shape { Circle(long r), Rect(long w, long h), Dot }` (design note 154:
    // cases with values), `enum Maybe<T> { Some(T value), Nothing }`: each case's number (its value, or its place in a
    // enum with values) and the types of the values it carries.
    void ScanEnums() {
        for (std::size_t i = 0; i + 2 < m_toks.size(); ++i) {
            if (m_toks[i].type != Tok::Ident || m_toks[i].text != "enum" || m_toks[i + 1].type != Tok::Ident) continue;
            const std::string en = m_toks[i + 1].text;
            EnumInfo info;
            if (m_toks[i + 2].type == Tok::Lt) info.typeParams = TypeParamNames(m_toks, i + 2);
            std::size_t j = i + 2;
            while (m_toks[j].type != Tok::LBrace && m_toks[j].type != Tok::End) ++j;   // `: byte`, `<T>`
            if (m_toks[j].type != Tok::LBrace) continue;
            m_enums.insert(en);
            double next = 0;
            for (++j; m_toks[j].type != Tok::RBrace && m_toks[j].type != Tok::End; ++j) {
                if (m_toks[j].type != Tok::Ident) continue;
                EnumCase c;
                c.name = m_toks[j].text;
                c.line = m_toks[j].line;
                c.column = m_toks[j].column;
                if (m_toks[j + 1].type == Tok::LParen) {   // `Rect(long w, long h)`: the types before each name
                    c.hasValues = true;
                    info.hasData = true;
                    std::size_t k = j + 2, from = k;
                    int depth = 0;
                    for (; m_toks[k].type != Tok::End; ++k) {
                        const Tok t = m_toks[k].type;
                        if (t == Tok::LParen || t == Tok::Lt) ++depth;
                        else if ((t == Tok::RParen || t == Tok::Gt) && depth > 0) --depth;
                        else if ((t == Tok::Comma || t == Tok::RParen) && depth == 0) {
                            // `Graze(double)`: natively each value has a type and a name (OS1002, design note 227)
                            if (m_scoped && k > from && (k - from < 2 || m_toks[k - 1].type != Tok::Ident) && !m_aliasError)
                                m_aliasError = std::make_unique<ScriptError>(
                                    "error OS1002: expected a name for the case's value, found '" + std::string(t == Tok::Comma ? "," : ")") + "'",
                                    m_toks[k].line, m_toks[k].column);
                            // `Low(from Small s)`: the value's type is Small (`from` says an error converts to the
                            // case; design note 234)
                            std::size_t typeAt = from;
                            if (k - from >= 3 && m_toks[from].type == Tok::Ident && m_toks[from].text == "from") ++typeAt;
                            if (k > from) c.types.push_back(Spell(typeAt, k - from >= 2 ? k - 1 : k));
                            from = k + 1;
                            if (t == Tok::RParen) break;
                        }
                    }
                    j = k;
                }
                if (m_toks[j + 1].type == Tok::Assign) {
                    bool neg = m_toks[j + 2].type == Tok::Minus;
                    const Token& v = m_toks[j + 2 + (neg ? 1 : 0)];
                    if (v.type == Tok::Number) next = neg ? -v.number : v.number;
                    else if (auto it = m_enumValues.find(en + "." + v.text); it != m_enumValues.end()) next = it->second;
                }
                c.value = next;
                m_enumValues[en + "." + c.name] = next;
                next += 1;
                info.cases.push_back(std::move(c));
                while (m_toks[j + 1].type != Tok::Comma && m_toks[j + 1].type != Tok::RBrace && m_toks[j + 1].type != Tok::End) ++j;
            }
            m_enumInfo[en] = std::move(info);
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
            else if (m_toks[j].type == Tok::Colon && m_toks[j + 1].type == Tok::Ident &&
                     (m_interfaces.count(m_toks[j + 1].text) || (m_scoped && IsCoreInterface(m_toks[j + 1].text))))
                m_userClasses.insert(m_toks[i + 1].text);   // `struct Circle : Shape` (design note 156), `struct P : Text`
            else if (m_toks[j].type == Tok::Colon && m_toks[j + 1].type == Tok::Ident && m_toks[SkipTypeSuffix(j + 2)].type == Tok::LBrace)
                withBase.push_back({m_toks[i + 1].text, m_toks[j + 1].text});
        }
        for (bool grew = true; grew;) {
            grew = false;
            for (auto& cb : withBase)
                if (!m_userClasses.count(cb.first) && m_userClasses.count(cb.second)) { m_userClasses.insert(cb.first); grew = true; }
        }
    }
    // ---- generics (design note 153; LANGUAGE_COMPLETENESS T-30, T-47) ----
    // `function Name<T, U: C>(` and `struct Name<T>` / `class Name<T>`: their type parameters' names, read before the
    // file is parsed, so a call or a literal before the declaration knows them.
    static std::vector<std::string> TypeParamNames(const std::vector<Token>& toks, std::size_t lt) {
        std::vector<std::string> out;
        int depth = 0, parens = 0;
        for (std::size_t j = lt; toks[j].type != Tok::End; ++j) {
            const Tok t = toks[j].type;
            if (t == Tok::Lt) ++depth;
            else if (t == Tok::Gt) { if (--depth == 0) break; }
            else if (t == Tok::LParen) ++parens;
            else if (t == Tok::RParen) --parens;
            else if (t == Tok::Ident && depth == 1 && parens == 0 &&
                     (toks[j - 1].type == Tok::Lt || toks[j - 1].type == Tok::Comma) && j - 1 >= lt)
                out.push_back(toks[j].text == "const" && toks[j + 1].type == Tok::Ident ? std::string() : toks[j].text);
        }
        return out;
    }
    void ScanGenerics() {
        for (std::size_t i = 0; i + 2 < m_toks.size(); ++i) {
            if (m_toks[i].type == Tok::Function && m_toks[i + 1].type == Tok::Ident && m_toks[i + 2].type == Tok::Lt) {
                m_genericFns[m_toks[i + 1].text] = TypeParamNames(m_toks, i + 2);
                ScanGenericShape(i);
            } else if (m_toks[i].type == Tok::Ident && m_toks[i].text == "import" && m_toks[i + 1].type == Tok::Ident &&
                       m_toks[i + 1].text == "okay.math") {   // the name okay.math is used by (design note 241)
                m_mathAlias = m_toks[i + 2].type == Tok::Ident && m_toks[i + 2].text == "as" && m_toks[i + 3].type == Tok::Ident
                                  ? m_toks[i + 3].text : std::string("math");
            }
            else if (m_toks[i].type == Tok::Ident && (m_toks[i].text == "struct" || m_toks[i].text == "class") &&
                     m_toks[i + 1].type == Tok::Ident && m_toks[i + 2].type == Tok::Lt && m_userClasses.count(m_toks[i + 1].text))
                m_genericClasses[m_toks[i + 1].text] = TypeParamNames(m_toks, i + 2);
        }
    }
    // ---- A generic call's type from where its value goes (design note 241), as the native checker: when every
    // argument of a parameter of type T is a literal, T is the type the result goes to (`long x = Max(1, 2)`,
    // `float f = math.Sin(0.7)`, `long? s = math.CheckedAdd(9223372036854775807, 1)`); with nowhere to go, a whole
    // literal is an int (`print(math.SaturatingAdd(9223372036854775807, 5))`: OS2003).
    struct GenericShape { std::vector<unsigned char> isT; bool optionalResult = false; };
    std::unordered_map<std::string, GenericShape> m_genericShapes;   // a function of one type parameter with `-> T`
    std::string m_mathAlias;                                          // `import okay.math [as m]`: "math" or m
    struct LiteralCall { std::vector<Token> starts; GenericShape shape; };
    std::unordered_map<const Expr*, LiteralCall> m_literalCalls;      // calls whose T the literals leave open
    struct PendingFit { const Expr* call; int line, column; std::string text; };
    std::vector<PendingFit> m_pendingFits;                            // OS2003 unless a type comes from the context
    /// `function Name<T>(T a, T b) -> T` at token i: which parameters are T, when the result is T or T?.
    void ScanGenericShape(std::size_t i) {
        const std::vector<std::string> tps = TypeParamNames(m_toks, i + 2);
        if (tps.size() != 1 || tps[0].empty()) return;
        std::size_t j = i + 2;
        for (int depth = 0; m_toks[j].type != Tok::End; ++j) {
            if (m_toks[j].type == Tok::Lt) ++depth;
            else if (m_toks[j].type == Tok::Gt && --depth == 0) break;
        }
        if (m_toks[++j].type != Tok::LParen) return;
        GenericShape sh;
        std::vector<std::size_t> seg;
        int depth = 0;
        for (++j; m_toks[j].type != Tok::End; ++j) {
            const Tok t = m_toks[j].type;
            if (depth == 0 && (t == Tok::Comma || t == Tok::RParen)) {
                std::size_t a = 0;
                while (a < seg.size() && (m_toks[seg[a]].text == "own" || m_toks[seg[a]].text == "ref")) ++a;
                if (!seg.empty()) sh.isT.push_back(seg.size() == a + 2 && m_toks[seg[a]].text == tps[0] ? 1 : 0);
                seg.clear();
                if (t == Tok::RParen) break;
                continue;
            }
            if (t == Tok::LParen || t == Tok::Lt || t == Tok::LBracket) ++depth;
            else if (t == Tok::RParen || t == Tok::Gt || t == Tok::RBracket) --depth;
            seg.push_back(j);
        }
        if (m_toks[j].type != Tok::RParen || m_toks[j + 1].type != Tok::ResultArrow || m_toks[j + 2].text != tps[0]) return;
        sh.optionalResult = m_toks[j + 3].type == Tok::Question && TouchesPrevious(j + 3);
        if (std::find(sh.isT.begin(), sh.isT.end(), 1) != sh.isT.end()) m_genericShapes[m_toks[i + 1].text] = sh;
    }
    /// The shape of a call of `name`: a generic function of the file, or one of okay.math's (our own okay/math.okay).
    const GenericShape* ShapeOf(const std::string& name) const {
        if (auto f = m_genericShapes.find(name); f != m_genericShapes.end() && !SeenLine(name)) return &f->second;
        if (m_mathAlias.empty() || name.size() <= m_mathAlias.size() + 1 || name.compare(0, m_mathAlias.size(), m_mathAlias) != 0 ||
            name[m_mathAlias.size()] != '.')
            return nullptr;
        static const std::map<std::string, GenericShape> kMath = [] {
            std::map<std::string, GenericShape> m;
            for (const char* f : {"Abs", "Trunc", "Ceil", "Round", "RoundEven", "Exp", "Exp2", "Log", "Log2", "Log10", "Sin",
                                  "Cos", "Tan", "Atan", "Asin", "Acos", "Sinh", "Cosh", "Tanh", "Asinh", "Acosh", "Atanh", "Cbrt"})
                m[f] = GenericShape{{1}, false};
            for (const char* f : {"CopySign", "Min", "Max", "MinOrFirst", "MaxOrFirst", "Fmod", "Hypot", "Pow", "Atan2",
                                  "SaturatingAdd", "SaturatingSub", "SaturatingMul"})
                m[f] = GenericShape{{1, 1}, false};
            for (const char* f : {"CheckedAdd", "CheckedSub", "CheckedMul", "CheckedDiv"}) m[f] = GenericShape{{1, 1}, true};
            m["Clamp"] = GenericShape{{1, 1, 1}, false};
            return m;
        }();
        auto f = kMath.find(name.substr(m_mathAlias.size() + 1));
        return f == kMath.end() ? nullptr : &f->second;
    }
    static const NumberExpr* LiteralOf(const Expr* e, bool* negative = nullptr) {
        if (auto* u = dynamic_cast<const UnaryExpr*>(e); u && u->op == Tok::Minus) {
            if (negative) *negative = true;
            e = u->e.get();
        }
        return dynamic_cast<const NumberExpr*>(e);
    }
    /// A whole literal that fits the whole number type k (the typed number model's ranges).
    static bool LiteralFits(const NumberExpr& n, bool negative, unsigned char k) {
        if (!n.wholeFits) return false;
        const std::uint64_t w = n.whole;
        switch (k) {
            case KI8: return negative ? w <= 128 : w <= 127;
            case KI16: return negative ? w <= 32768 : w <= 32767;
            case KI32: case KInt: return negative ? w <= 2147483648ull : w <= 2147483647ull;
            case KI64: return negative ? w <= 9223372036854775808ull : w <= 9223372036854775807ull;
            case KU8: return !negative ? w <= 255 : w == 0;
            case KU16: return !negative ? w <= 65535 : w == 0;
            case KU32: return !negative ? w <= 4294967295ull : w == 0;
            case KU64: return !negative || w == 0;
            default: return true;
        }
    }
    /// A call just read: when its T is left open by literals, kept for its context, and a whole literal past int noted.
    void NoteLiteralCall(const std::string& name, const CallExpr& call, const std::vector<Token>& starts) {
        if (!m_scoped) return;
        const GenericShape* sh = ShapeOf(name);
        if (!sh || call.args.size() != sh->isT.size() || starts.size() != call.args.size()) return;
        for (const std::string& n : call.argNames) if (!n.empty()) return;
        bool any = false;
        for (std::size_t i = 0; i < call.args.size(); ++i) {
            if (!sh->isT[i]) continue;
            if (!LiteralOf(call.args[i].get())) return;   // a typed argument decides T
            any = true;
        }
        if (!any) return;
        m_literalCalls[&call] = LiteralCall{starts, *sh};
        for (std::size_t i = 0; i < call.args.size(); ++i) {
            bool neg = false;
            const NumberExpr* n = sh->isT[i] ? LiteralOf(call.args[i].get(), &neg) : nullptr;
            if (n && n->isWhole && !n->isInt && !LiteralFits(*n, neg, KI32)) {
                m_pendingFits.push_back({&call, starts[i].line, starts[i].column,
                                         (neg ? "-" : "") + (n->wholeFits ? std::to_string(n->whole) : starts[i].text)});
                break;
            }
        }
    }
    /// `value` goes to a place of number type k (a declaration, an assignment, a `return`): a call noted above takes k
    /// as its T, each literal of a T parameter converted to it (`as k`); one that does not fit is OS2003.
    void LiteralsTakeType(Expr* value, unsigned char k) {
        if (m_literalCalls.empty() || !value || !IsExactNumberKind(k)) return;
        auto it = m_literalCalls.find(value);
        if (it == m_literalCalls.end()) return;
        auto* call = static_cast<CallExpr*>(value);
        const LiteralCall lc = it->second;
        m_literalCalls.erase(it);
        m_pendingFits.erase(std::remove_if(m_pendingFits.begin(), m_pendingFits.end(),
                                           [&](const PendingFit& p) { return p.call == value; }), m_pendingFits.end());
        const bool floatTarget = IsFloatKind(k);
        for (std::size_t i = 0; i < call->args.size(); ++i) {
            bool neg = false;
            const NumberExpr* n = lc.shape.isT[i] ? LiteralOf(call->args[i].get(), &neg) : nullptr;
            if (!n || n->isInt) continue;
            if (!floatTarget && !n->isWhole) continue;   // a float literal where a whole number goes: as before
            if (!floatTarget && !LiteralFits(*n, neg, k))
                throw ScriptError("error OS2003: " + std::string(neg ? "-" : "") + std::to_string(n->whole) + " does not fit in " +
                                  KindWord(k), lc.starts[i].line, lc.starts[i].column);
            auto cast = std::make_unique<CastExpr>(KindWord(k), std::move(call->args[i]));
            cast->line = call->line;
            call->args[i] = std::move(cast);
        }
    }
    /// The earliest whole literal past int that no context gave a type (OS2003), once the file is read.
    void CheckPendingFits() const {
        const PendingFit* first = nullptr;
        for (const PendingFit& p : m_pendingFits)
            if (!first || p.line < first->line || (p.line == first->line && p.column < first->column)) first = &p;
        if (first) throw ScriptError("error OS2003: " + first->text + " does not fit in int", first->line, first->column);
    }
    bool IsFnTypeParam(const Token& t) const {
        if (t.type != Tok::Ident) return false;
        for (const std::string& n : m_fnTypeParams) if (n == t.text) return true;
        return false;
    }
    // `<T, U: Ordered, F: (T) => T>` after a function's name: its type parameters, each with its constraint as written.
    // A constraint is one of the language's (Ordered; math.Number, math.Integer, math.Floating with `import okay.math`,
    // as natively) or a function type; a `const` type parameter is not in the script VM yet.
    std::vector<FunctionDecl::TypeParam> ParseTypeParams() {
        std::vector<FunctionDecl::TypeParam> out;
        Expect(Tok::Lt, "'<'");
        do {
            const Token& at = Peek();
            if (at.type == Tok::Ident && at.text == "const" && m_toks[m_pos + 1].type == Tok::Ident)
                throw ScriptError("a `const` type parameter (`const long N`) is not in the script VM yet: compile the "
                                  "program with `okayscript run`", at.line, at.column);
            FunctionDecl::TypeParam tp;
            tp.name = Expect(Tok::Ident, "type parameter name").text;
            tp.line = at.line;
            tp.column = at.column;
            if (IsLanguageTypeName(tp.name))
                throw ScriptError("error OS2004: `" + tp.name + "` is a type of the language: give the type parameter "
                                  "another name", at.line, at.column);
            for (const auto& o : out)
                if (o.name == tp.name)
                    throw ScriptError("error OS2004: the type parameter `" + tp.name + "` is written twice", at.line, at.column);
            if (Match(Tok::Colon)) {
                const Token& c = Peek();
                const std::size_t from = m_pos;
                int depth = 0;
                while (!Check(Tok::End)) {
                    const Tok t = Peek().type;
                    if (t == Tok::LParen || t == Tok::Lt) ++depth;
                    else if ((t == Tok::RParen || t == Tok::Gt) && depth > 0) --depth;
                    else if ((t == Tok::Comma || t == Tok::Gt) && depth == 0) break;
                    ++m_pos;
                }
                tp.constraint = Spell(from, m_pos);
                tp.line = c.line;
                tp.column = c.column;
                CheckConstraint(tp.constraint, c);
            }
            out.push_back(std::move(tp));
        } while (Match(Tok::Comma));
        Expect(Tok::Gt, "'>'");
        return out;
    }
    bool ImportsMath() const {
        for (std::size_t i = 0; i + 1 < m_toks.size(); ++i)
            if (m_toks[i].type == Tok::Ident && m_toks[i].text == "import" && m_toks[i + 1].text == "okay.math")
                return true;
        return false;
    }
    void CheckConstraint(const std::string& c, const Token& at) const {
        if (c.empty()) throw ScriptError("parse error: expected a constraint after ':', got " + GotText(), at.line, at.column);
        if (c == "Ordered" || c[0] == '(') return;   // a function type: what the argument's calls need
        if (c == "math.Number" || c == "math.Integer" || c == "math.Floating") {
            if (!ImportsMath()) throw ScriptError("error OS2001: unknown type `" + c + "`", at.line, at.column);
            return;
        }
        if (m_interfaces.count(c)) return;
        if (const std::size_t plus = c.find('+'); plus != std::string::npos) {   // `T: Shape + Named` (design note 156)
            CheckConstraint(c.substr(0, plus), at);
            CheckConstraint(c.substr(plus + 1), at);
            return;
        }
        throw ScriptError("error OS2001: unknown type `" + c + "`", at.line, at.column);
    }
    // The type parameter a parameter starting at token i is written as: `T a` (its index), `T[] a` or `List<T> a`
    // (index | 0x40, its items); -1 otherwise.
    signed char ParamTypeParamAt(std::size_t i, const std::vector<FunctionDecl::TypeParam>& tps) const {
        auto index = [&](const Token& t) -> int {
            if (t.type != Tok::Ident) return -1;
            for (std::size_t k = 0; k < tps.size(); ++k) if (tps[k].name == t.text) return (int)k;
            return -1;
        };
        while (m_toks[i].type == Tok::Ident && (m_toks[i].text == "own" || m_toks[i].text == "ref") &&
               m_toks[i + 1].type == Tok::Ident && m_toks[i + 2].type != Tok::Comma && m_toks[i + 2].type != Tok::RParen)
            ++i;   // `own T a` (design note 242)
        if (int k = index(m_toks[i]); k >= 0) {
            if (m_toks[i + 1].type == Tok::Ident) return (signed char)k;
            if (m_toks[i + 1].type == Tok::LBracket && m_toks[i + 2].type == Tok::RBracket && m_toks[i + 3].type == Tok::Ident)
                return (signed char)(k | 0x40);
            return -1;
        }
        if (m_toks[i].type == Tok::Ident && m_toks[i].text == "List" && m_toks[i + 1].type == Tok::Lt &&
            m_toks[i + 3].type == Tok::Gt && m_toks[i + 4].type == Tok::Ident)
            if (int k = index(m_toks[i + 2]); k >= 0) return (signed char)(k | 0x40);
        return -1;
    }
    // The type written in tokens [from, to) as a type argument: the hidden parameter of a type parameter of the
    // function being read (`Max<T>(..)` inside a generic function), else its name as text (`unsigned int`, `P`).
    ExprPtr TypeArgValue(std::size_t from, std::size_t to) const {
        if (to == from + 1 && IsFnTypeParam(m_toks[from])) return VarOf("__tp_" + m_toks[from].text, m_toks[from].line);
        CheckTypeWords(from, to);
        std::string word;
        const int n = BuiltinTypeAt(from, word);
        if (n && from + (std::size_t)n == to) return std::make_unique<StringExpr>(word);
        return std::make_unique<StringExpr>(Spell(from, to));
    }
    // `<A, B>` at m_pos (ending before token `end`): each type argument (TypeArgValue), m_pos left at `end`.
    std::vector<ExprPtr> ParseTypeArgs(std::size_t end) {
        std::vector<ExprPtr> out;
        std::size_t from = m_pos + 1;
        int depth = 0;
        for (std::size_t j = m_pos + 1; j < end; ++j) {
            const Tok t = m_toks[j].type;
            if (t == Tok::Lt) ++depth;
            else if (t == Tok::Gt && depth > 0) --depth;
            if ((t == Tok::Comma && depth == 0) || (t == Tok::Gt && j + 1 == end)) {
                out.push_back(TypeArgValue(from, j));
                from = j + 1;
            }
        }
        m_pos = end;
        return out;
    }
    // ---- enums (design note 154; LANGUAGE_COMPLETENESS S-96, T-24, T-25, T-28) ----
    // A case's value as the VM holds it: __enum("Color", "Green", 5) (a plain case; design note 142).
    static ExprPtr EnumCaseValue(const std::string& en, const std::string& cs, double value, int line) {
        auto e = std::make_unique<CallExpr>("__enum");
        e->line = line;
        e->args.push_back(std::make_unique<StringExpr>(en));
        e->args.push_back(std::make_unique<StringExpr>(cs));
        e->args.push_back(std::make_unique<NumberExpr>(value));
        return e;
    }
    static std::string Carries(std::size_t n) {
        return n == 0 ? "no values" : std::to_string(n) + (n == 1 ? " value" : " values");
    }
    // `name` (one name token, its dots inside) at an enum: `E.Case`, `E.Case(..)` (a case with values), `E.Count`,
    // `E.Cases()`, `E.FromValue(n)`, and members of a case (`E.Case.Name()`). nullptr when `name` is no such thing.
    // `typeArgs`: `Maybe<long>.Some(..)`'s (each value written as a type parameter is converted to its type).
    ExprPtr EnumName(const std::string& name, int line, int col, const std::vector<std::string>* typeArgs) {
        const std::size_t dot = name.find('.');
        if (dot == std::string::npos) return nullptr;
        const std::string en = name.substr(0, dot);
        auto info = m_enumInfo.find(en);
        if (info == m_enumInfo.end()) return nullptr;
        const EnumInfo& ei = info->second;
        const std::string rest = name.substr(dot + 1);
        auto plainOnly = [&](const std::string& what) {
            if (ei.hasData)
                throw ScriptError("error OS2134: `" + en + "." + what + "` is for a plain enum; " + en +
                                  "'s cases carry values (use meta.Cases<" + en + "> to walk them)", line, col);
        };
        if (rest == "Count") return std::make_unique<NumberExpr>((double)ei.cases.size());
        if (rest == "Cases" && Check(Tok::LParen)) {
            plainOnly("Cases");
            Expect(Tok::LParen, "'('");
            Expect(Tok::RParen, "')'");
            auto list = std::make_unique<ArrayExpr>();
            list->line = line;
            for (const EnumCase& c : ei.cases) list->elems.push_back(EnumCaseValue(en, c.name, c.value, line));
            return list;
        }
        if (rest == "FromValue" && Check(Tok::LParen)) {   // __enum_from(n, "E", "Case", value, ...): an E?
            plainOnly("FromValue");
            ++m_pos;
            auto call = std::make_unique<CallExpr>("__enum_from");
            call->line = line;
            call->args.push_back(ParseExpression());
            Expect(Tok::RParen, "')'");
            call->args.push_back(std::make_unique<StringExpr>(en));
            for (const EnumCase& c : ei.cases) {
                call->args.push_back(std::make_unique<StringExpr>(c.name));
                call->args.push_back(std::make_unique<NumberExpr>(c.value));
            }
            return call;
        }
        const std::size_t dot2 = rest.find('.');
        const std::string cs = rest.substr(0, dot2);
        const EnumCase* c = FindCase(en + "." + cs);
        if (!c) return nullptr;
        const std::string tail = dot2 == std::string::npos ? std::string() : rest.substr(dot2 + 1);
        ExprPtr e;
        if (c->hasValues) {
            if (!tail.empty() || !Check(Tok::LParen) || Peek().line != line)
                throw ScriptError("error OS2005: `" + en + "." + cs + "` carries " + Carries(c->types.size()) +
                                  ": write " + en + "." + cs + "(..)", line, col);
            ++m_pos;
            auto call = std::make_unique<CallExpr>("__enum_case");   // __enum_case("E", "Case", n, "types", values...)
            call->line = line;
            std::vector<ExprPtr> values;
            std::vector<std::string> unusedNames;
            ParseCallArguments(values, unusedNames);
            Expect(Tok::RParen, "')'");
            if (values.size() != c->types.size())
                throw ScriptError("error OS2005: `" + en + "." + cs + "` carries " + Carries(c->types.size()) + ", got " +
                                  std::to_string(values.size()), line, col);
            std::string types;
            for (std::size_t i = 0; i < c->types.size(); ++i) {
                std::string t = c->types[i];
                for (std::size_t k = 0; k < ei.typeParams.size(); ++k)   // `Some(T value)`: T's type argument, if written
                    if (t == ei.typeParams[k]) t = typeArgs && k < typeArgs->size() ? (*typeArgs)[k] : std::string();
                if (t.find('<') != std::string::npos || IsFnTypeParam(Token{Tok::Ident, t, 0, 0})) t.clear();
                types += (i ? "\x1f" : "") + t;
            }
            call->args.push_back(std::make_unique<StringExpr>(en));
            call->args.push_back(std::make_unique<StringExpr>(cs));
            call->args.push_back(std::make_unique<NumberExpr>(c->value));
            call->args.push_back(std::make_unique<StringExpr>(types));
            for (ExprPtr& v : values) call->args.push_back(std::move(v));
            return call;
        }
        if (tail.empty() && Check(Tok::LParen) && Peek().line == line)
            throw ScriptError("error OS2005: `" + en + "." + cs + "` carries no values: leave the ( ) out", line, col);
        e = EnumCaseValue(en, cs, c->value, line);
        if (tail.empty()) return e;
        return MemberPath(std::move(e), tail, false);   // `Color.Green.Name()`: the members after the case
    }
    // `T x = v` (v converted to the type T stands for: __tp_as) or `T x` / `T()` (its zero: __tp_zero).
    static ExprPtr TypeParamValue(ExprPtr init, const std::string& tp, int line) {
        auto call = std::make_unique<CallExpr>(init ? "__tp_as" : "__tp_zero");
        call->line = line;
        if (init) call->args.push_back(std::move(init));
        call->args.push_back(VarOf("__tp_" + tp, line));
        return call;
    }
    static std::string TypeParamList(const std::string& name, const std::vector<std::string>& tps) {
        std::string s = name + "<";
        for (std::size_t i = 0; i < tps.size(); ++i) s += (i ? ", " : "") + tps[i];
        return s + ">";
    }
    void CheckTypeArgCount(const std::string& name, const std::vector<std::string>& tps, std::size_t got, int line, int col) const {
        if (got == tps.size()) return;
        throw ScriptError("error OS2056: `" + name + "` takes " + std::to_string(tps.size()) + " type argument" +
                          (tps.size() == 1 ? "" : "s") + " (" + TypeParamList(name, tps) + "), got " + std::to_string(got),
                          line, col);
    }
    static void AddTypeArgs(std::vector<ExprPtr>& args, std::vector<std::string>& names, std::vector<ExprPtr> targs,
                            const std::vector<std::string>& tps) {
        names.resize(args.size());
        for (std::size_t i = 0; i < targs.size() && i < tps.size(); ++i) {
            args.push_back(std::move(targs[i]));
            names.push_back("__tp_" + tps[i]);
        }
    }

    // The base of the class declared at m_pos is a plain class: it is a plain class that extends it.
    bool BaseIsUserClass() const {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && m_toks[i].text != "class" && m_toks[i].text != "struct") ++i;
        if (m_toks[i].type != Tok::Ident || m_toks[i + 1].type != Tok::Ident) return false;
        i = SkipTypeSuffix(i + 2);
        return m_toks[i].type == Tok::Colon && m_toks[i + 1].type == Tok::Ident &&
               (m_userClasses.count(m_toks[i + 1].text) || m_interfaces.count(m_toks[i + 1].text) ||
                (m_scoped && IsCoreInterface(m_toks[i + 1].text)));
    }
    struct StructTypedField { std::string owner, field, type; int line = 0, column = 0; };
    std::vector<StructTypedField> m_structFields;   // fields whose type is a struct of the file (CheckInterfaces)
    // `struct Name` is declared in the file (a value type: a field of it starts as its zero value).
    bool IsStructName(const std::string& n) const {
        for (std::size_t i = 0; i + 1 < m_toks.size(); ++i)
            if (m_toks[i].type == Tok::Ident && m_toks[i].text == "struct" && m_toks[i + 1].type == Tok::Ident &&
                m_toks[i + 1].text == n && m_toks[SkipTypeSuffix(i + 2)].type != Tok::Lt)
                return m_userClasses.count(n) != 0;
        return false;
    }
    // okay.core's interfaces a struct lists to have methods made from its fields (T-60, design note 224)
    static bool IsCoreInterface(const std::string& n) {
        return n == "Text" || n == "Equality" || n == "Hashing" || n == "Ordered" || n == "Copying";
    }
    // ---- `when` and the build values (design note 157; C-8, C-18): a choice made before the script runs, from what it
    // runs on (`os`, `arch`; the VM is never a release build) and the file's top-level `const bool` flags. Only the
    // chosen block is read; the others are skipped, as natively they are not checked.
    static const char* HostOs() {
#ifdef _WIN32
        return "windows";
#else
        return "linux";
#endif
    }
    static const char* HostArch() {
#if defined(__aarch64__) || defined(_M_ARM64)
        return "arm64";
#else
        return "x64";
#endif
    }
    bool AtWhen() const {
        return Check(Tok::Ident) && Peek().text == "when" && m_toks[m_pos + 1].line == Peek().line &&
               (m_toks[m_pos + 1].type == Tok::Ident || m_toks[m_pos + 1].type == Tok::Not || m_toks[m_pos + 1].type == Tok::LParen);
    }
    // The file's top-level `const bool NAME = true|false` (a build flag `when` may test).
    bool BoolFlag(const std::string& name, bool& value) const {
        for (std::size_t i = 0; i + 4 < m_toks.size(); ++i) {
            if (m_toks[i].type != Tok::Ident || m_toks[i].text != "const" || (i > 0 && m_toks[i - 1].line == m_toks[i].line &&
                                                                              m_toks[i - 1].text != "public"))
                continue;
            std::size_t n = i + 1;
            if (m_toks[n].type == Tok::Ident && m_toks[n].text == "bool") ++n;
            if (m_toks[n].type != Tok::Ident || m_toks[n].text != name || m_toks[n + 1].type != Tok::Assign) continue;
            const Tok v = m_toks[n + 2].type;
            if (v != Tok::True && v != Tok::False) continue;
            value = v == Tok::True;
            return true;
        }
        return false;
    }
    bool WhenOr() {
        bool v = WhenAnd();
        while (Match(Tok::Or)) { const bool r = WhenAnd(); v = v || r; }
        return v;
    }
    bool WhenAnd() {
        bool v = WhenNot();
        while (Match(Tok::And)) { const bool r = WhenNot(); v = v && r; }
        return v;
    }
    bool WhenNot() {
        if (Match(Tok::Not)) return !WhenNot();
        if (Match(Tok::LParen)) {
            const bool v = WhenOr();
            Expect(Tok::RParen, "')'");
            return v;
        }
        const Token name = Expect(Tok::Ident, "a build constant");
        if (name.text == "release" || name.text == "panic_hook" || name.text == "object" || name.text == "freestanding" ||
            name.text == "hosted")
            return false;
        if (name.text == "debug") return true;
        bool flag = false;
        if (BoolFlag(name.text, flag)) return flag;
        const bool isOs = name.text == "os";
        if (!isOs && name.text != "arch")
            throw ScriptError("error OS2099: `" + name.text + "` is not a build constant: `when` tests `os`, `arch`, `release`, "
                              "`debug`, `panic_hook`, `object`, `freestanding`, `hosted` or a top-level `const bool` of the program file "
                              "(a build flag, set with `-D NAME=true`)", name.line, name.column);
        if (!Check(Tok::Eq) && !Check(Tok::Ne))
            throw ScriptError("parse error: expected `==` or `!=` after `" + name.text + "`, got " + GotText(), Peek().line, Peek().column);
        const bool eq = Check(Tok::Eq);
        ++m_pos;
        const Token value = Expect(Tok::Ident, "a value");
        // the same values as the native compiler's (ModuleParser.cpp): web and wasm32 are the wasm32 target's
        const bool known = isOs ? (value.text == "linux" || value.text == "windows" || value.text == "web")
                                : (value.text == "x64" || value.text == "arm64" || value.text == "wasm32");
        if (!known)
            throw ScriptError("error OS2099: `" + value.text + "` is not a value of `" + name.text + "` (" +
                              (isOs ? "linux, windows or web" : "x64, arm64 or wasm32") + ")", value.line, value.column);
        const bool same = value.text == (isOs ? HostOs() : HostArch());
        return eq ? same : !same;
    }
    // `when c { } else when d { } else { }` at m_pos: `chosen(true)` reads the block taken (m_pos after its '{', it
    // reads to the '}'), every other block is skipped. Each condition is still checked.
    template <class Read> void WhenChain(Read read) {
        bool taken = false;
        for (;;) {
            bool cond = true;
            if (Check(Tok::Ident) && Peek().text == "when") {
                ++m_pos;
                cond = WhenOr();
            }
            Expect(Tok::LBrace, "'{' after the condition of `when`");
            if (cond && !taken) {
                taken = true;
                read();
                Expect(Tok::RBrace, "'}'");
            } else {
                int depth = 1;
                while (depth > 0 && !Check(Tok::End)) {
                    if (Check(Tok::LBrace)) ++depth;
                    else if (Check(Tok::RBrace)) --depth;
                    ++m_pos;
                }
            }
            if (!Check(Tok::Else)) return;
            ++m_pos;
            if (!(Check(Tok::Ident) && Peek().text == "when") && !Check(Tok::LBrace))
                throw ScriptError("parse error: expected `when` or '{' after `else`, got " + GotText(), Peek().line, Peek().column);
        }
    }
    // ---- interfaces (design note 156; LANGUAGE_COMPLETENESS T-38 to T-42, T-57) ----
    // `interface Name [<T>] [: Base, ..] { function M(this) -> R  function D(this) { default body } }`: the names, read
    // before the file is parsed (a struct may name one before it is declared).
    void ScanInterfaces() {
        for (std::size_t i = 0; i + 2 < m_toks.size(); ++i)
            if (m_toks[i].type == Tok::Ident && m_toks[i].text == "interface" && m_toks[i + 1].type == Tok::Ident &&
                (i == 0 || m_toks[i - 1].line != m_toks[i].line || m_toks[i - 1].text == "public"))
            {
                m_interfaces.insert(m_toks[i + 1].text);
                if (m_toks[i + 2].type == Tok::Lt) {   // `interface Source<T>`: its type parameters (T-42)
                    std::string list;
                    int n = 0;
                    for (std::size_t q = i + 3; m_toks[q].type != Tok::Gt && m_toks[q].type != Tok::End && m_toks[q].line == m_toks[i].line; ++q)
                        if (m_toks[q].type == Tok::Ident && (m_toks[q - 1].type == Tok::Lt || m_toks[q - 1].type == Tok::Comma)) {
                            list += (n ? ", " : "") + m_toks[q].text;
                            ++n;
                        }
                    if (n) m_genericIfaces[m_toks[i + 1].text] = {n, list};
                }
                // one whose methods take or give `Self` is a constraint only (OS2122, T-45; design note 213)
                ForEachBodyToken(i + 2, [&](std::size_t q) {
                    if (m_toks[q].type == Tok::Ident && m_toks[q].text == "Self") m_selfIfaces.insert(m_toks[i + 1].text);
                });
            }
    }
    std::set<std::string> m_selfIfaces;
    // ---- tuple types (design note 218): `(long, bool) p = ..` and `-> (long, long)` convert and check their items
    std::vector<std::string> m_pendingTupleTypes, m_resultTupleNext, m_resultTuple;
    /// The item types written in the tuple type whose `(` is at `open`, each as its words.
    std::vector<std::string> TupleTypesAt(std::size_t open) const {
        std::vector<std::string> out;
        std::size_t start = open + 1;
        for (std::size_t q = open + 1, depth = 0; m_toks[q].type != Tok::End; ++q) {
            const Tok t = m_toks[q].type;
            if (t == Tok::LParen || t == Tok::Lt || t == Tok::LBracket) { ++depth; continue; }
            if ((t == Tok::RParen || t == Tok::Gt || t == Tok::RBracket) && depth > 0) { --depth; continue; }
            if ((t == Tok::Comma && depth == 0) || t == Tok::RParen) {
                out.push_back(Spell(start, q));
                start = q + 1;
                if (t == Tok::RParen) break;
            }
        }
        return out;
    }
    /// `value` given where the tuple type `types` is wanted: a written tuple's items checked while reading (OS2002, its
    /// count OS2002), and the value made `__tuple_as(value, "T", "U")`, which converts and checks each item when it runs.
    ExprPtr TupleTyped(ExprPtr value, const std::vector<std::string>& types, int line, int column) {
        if (auto* t = dynamic_cast<const CallExpr*>(value.get()); t && t->name == "__tuple") {
            std::string shown = "(";
            for (std::size_t k = 0; k < types.size(); ++k) shown += (k ? ", " : "") + types[k];
            shown += ")";
            if (t->args.size() != types.size())
                throw ScriptError("error OS2002: expected " + shown + ", found a tuple of " + std::to_string(t->args.size()) +
                                  " items", line, column);
            for (std::size_t k = 0; k < types.size(); ++k)
                CheckValue((unsigned char)(TypeKind(types[k]) & 0x0F), t->args[k].get(), line, column);
        }
        auto call = std::make_unique<CallExpr>("__tuple_as");
        call->line = line;
        call->args.push_back(std::move(value));
        for (const std::string& ty : types) call->args.push_back(std::make_unique<StringExpr>(ty));
        call->argNames.assign(call->args.size(), std::string());
        return call;
    }
    /// Each token inside the braces of the body that starts at the first `{` from `from` (nested braces included).
    template <class F> void ForEachBodyToken(std::size_t from, F f) const {
        std::size_t q = from;
        while (m_toks[q].type != Tok::LBrace && m_toks[q].type != Tok::End) ++q;
        for (int d = 0; m_toks[q].type != Tok::End; ++q) {
            if (m_toks[q].type == Tok::LBrace) ++d;
            else if (m_toks[q].type == Tok::RBrace && --d == 0) break;
            else f(q);
        }
    }
    std::map<std::string, std::pair<int, std::string>> m_genericIfaces;   // interface -> its type parameters (count, list)
    bool m_inInterface = false;
    /// `Self` written outside an interface and a struct's or class's methods (OS2121), and an interface whose methods
    /// use `Self` as a value's type (OS2122), as natively (T-45, design note 213).
    void CheckSelfType(std::size_t typeAt, const std::string& iface) const {
        if (!m_scoped) return;
        const Token& t = m_toks[typeAt];
        if (t.type == Tok::Ident && t.text == "Self" && m_classNames.empty() && !m_inInterface)
            throw ScriptError("error OS2121: `Self` is the type a method belongs to: it can be written in an interface and "
                              "in the methods of a struct or class, not here", t.line, t.column);
        if (t.type == Tok::Ident && m_toks[typeAt + 1].type != Tok::Lt)   // `Source s` of `interface Source<T>` (T-42)
            if (auto g = m_genericIfaces.find(t.text); g != m_genericIfaces.end())
                throw ScriptError("error OS2056: `" + t.text + "` takes " + std::to_string(g->second.first) +
                                  (g->second.first == 1 ? " type argument" : " type arguments") + " (" + t.text + "<" +
                                  g->second.second + ">), got 0", t.line, t.column);
        if (!iface.empty() && m_selfIfaces.count(iface))
            throw ScriptError("error OS2122: " + iface + " is a constraint only (its methods take or give `Self`, the type "
                              "that implements it): write a generic, `function F<T: " + iface + ">(T x)`", t.line, t.column);
    }
    bool InterfaceAhead() const {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && (m_toks[i].text == "public" || m_toks[i].text == "internal")) ++i;
        return m_toks[i].type == Tok::Ident && m_toks[i].text == "interface" && m_toks[i + 1].type == Tok::Ident &&
               m_interfaces.count(m_toks[i + 1].text);
    }
    struct InterfaceInfo { std::vector<std::string> bases, required; int line = 0, column = 0; };
    std::map<std::string, InterfaceInfo> m_ifaceInfo;
    // An interface: kept as a UserClass marked `isInterface`, its default bodies its methods (a struct that does not
    // write one gets it, BasicRuntime::FindMethod); the methods without a body are what a struct must have.
    void ParseInterface() {
        struct InIface { bool& b; bool was; ~InIface() { b = was; } } inIface{m_inInterface, m_inInterface};
        m_inInterface = true;
        while (Check(Tok::Ident) && Peek().text != "interface") ++m_pos;
        ++m_pos;
        const Token nameTok = Peek();
        const std::string name = Expect(Tok::Ident, "interface name").text;
        m_pos = SkipTypeSuffix(m_pos);   // `interface Ranked<T>`: its type parameters are erased
        UserClass cls;
        cls.name = name;
        cls.isInterface = true;
        InterfaceInfo info;
        info.line = nameTok.line;
        info.column = nameTok.column;
        if (Match(Tok::Colon)) {
            do {
                const Token& b = Peek();
                const std::string base = Expect(Tok::Ident, "an interface").text;
                m_pos = SkipTypeSuffix(m_pos);
                if (!m_interfaces.count(base))
                    throw ScriptError("error OS2001: `" + base + "` is not an interface of this file", b.line, b.column);
                cls.interfaces.push_back(base);
            } while (Match(Tok::Comma));
        }
        info.bases = cls.interfaces;
        Expect(Tok::LBrace, "'{'");
        while (!Check(Tok::RBrace) && !Check(Tok::End)) {
            if (Match(Tok::Semicolon)) continue;
            SkipModifiers();
            const Token& at = Peek();
            if (!Check(Tok::Function) || m_toks[m_pos + 1].type != Tok::Ident)
                throw ScriptError("parse error: an interface holds methods (`function Name(this) -> Type`), found " + GotText(),
                                  at.line, at.column);
            const std::string mname = m_toks[m_pos + 1].text;
            // a body when a '{' follows the parameters (and the result) on the line where they end
            std::size_t i = m_pos + 2;
            int depth = 0;
            for (; m_toks[i].type != Tok::End; ++i) {
                if (m_toks[i].type == Tok::LParen) ++depth;
                else if (m_toks[i].type == Tok::RParen && --depth == 0) break;
            }
            std::size_t j = i + 1;
            while (m_toks[j].type != Tok::End && m_toks[j].type != Tok::LBrace && m_toks[j].line == m_toks[i].line) ++j;
            if (m_toks[j].type == Tok::LBrace && m_toks[j].line == m_toks[j - 1].line) {
                std::string ignored;
                MethodDef md;
                md.decl = ParseFunction(ignored);
                md.decl.name = name + "." + mname;
                md.isPublic = true;
                cls.methods[mname] = std::move(md);
            } else {
                info.required.push_back(mname);
                m_pos = j;
            }
        }
        Expect(Tok::RBrace, "'}'");
        if (m_classes.count(name)) throw ScriptError("there's already a type named '" + name + "'", nameTok.line, nameTok.column);
        m_ifaceInfo[name] = std::move(info);
        m_classes.emplace(name, std::move(cls));
    }
    // Every method an interface needs (its own without a body and its bases'), with the interface that asks for it.
    void RequiredMethods(const std::string& iface, std::vector<std::pair<std::string, std::string>>& out,
                         std::set<std::string>& seen) const {
        if (!seen.insert(iface).second) return;
        auto it = m_ifaceInfo.find(iface);
        if (it == m_ifaceInfo.end()) return;
        for (const std::string& m : it->second.required) out.push_back({m, iface});
        for (const std::string& b : it->second.bases) RequiredMethods(b, out, seen);
    }
    bool HasDefault(const std::string& iface, const std::string& method, std::set<std::string>& seen) const {
        if (!seen.insert(iface).second) return false;
        auto c = m_classes.find(iface);
        if (c != m_classes.end() && c->second.methods.count(method)) return true;
        auto it = m_ifaceInfo.find(iface);
        if (it != m_ifaceInfo.end())
            for (const std::string& b : it->second.bases) if (HasDefault(b, method, seen)) return true;
        return false;
    }
    // After the file is read: an interface that extends itself (OS2004), and a struct or class without a method one of
    // its interfaces needs (OS2063, at the struct's name), as natively.
    void CheckInterfaces() const {
        // a struct that lists one of okay.core's interfaces, and a field of a struct type that has neither the method nor
        // the interface: natively OS2132 at the field (T-60, design note 224)
        static const std::pair<const char*, const char*> kMade[] = {
            {"Equality", "Equals"}, {"Hashing", "Hash"}, {"Ordered", "Compare"}, {"Copying", "Copy"}, {"Text", "AppendText"}};
        for (const StructTypedField& sf : m_structFields) {
            auto owner = m_classes.find(sf.owner);
            auto type = m_classes.find(sf.type);
            if (owner == m_classes.end() || type == m_classes.end()) continue;
            for (const auto& im : kMade) {
                const auto& li = owner->second.interfaces;
                const auto& ti = type->second.interfaces;
                if (std::find(li.begin(), li.end(), im.first) == li.end()) continue;
                if (std::find(ti.begin(), ti.end(), im.first) != ti.end() || type->second.methods.count(im.second)) continue;
                throw ScriptError("error OS2132: " + std::string(im.first) + "'s `" + im.second + "` is made field by field, and "
                                  "the field `" + sf.field + "` (" + sf.type + ") of " + sf.owner + " cannot take part (give " +
                                  sf.type + " the same interface, or write the method by hand)", sf.line, sf.column);
            }
        }
        for (const auto& kv : m_ifaceInfo) {
            std::vector<std::string> todo = kv.second.bases;
            std::set<std::string> seen;
            while (!todo.empty()) {
                const std::string b = todo.back();
                todo.pop_back();
                if (b == kv.first)
                    throw ScriptError("error OS2004: " + kv.first + " extends itself (through the interfaces it extends)",
                                      kv.second.line, kv.second.column);
                if (!seen.insert(b).second) continue;
                auto it = m_ifaceInfo.find(b);
                if (it != m_ifaceInfo.end()) todo.insert(todo.end(), it->second.bases.begin(), it->second.bases.end());
            }
        }
        for (const auto& kv : m_classes) {
            const UserClass& c = kv.second;
            if (c.isInterface) continue;
            for (const std::string& iface : c.interfaces) {
                std::vector<std::pair<std::string, std::string>> need;
                std::set<std::string> seen;
                RequiredMethods(iface, need, seen);
                for (const auto& m : need) {
                    bool has = false;
                    for (const UserClass* k = &c; k && !has;) {
                        has = k->methods.count(m.first) != 0;
                        auto b = k->base.empty() ? m_classes.end() : m_classes.find(k->base);
                        k = b == m_classes.end() ? nullptr : &b->second;
                    }
                    std::set<std::string> seenDefault;
                    if (!has && !HasDefault(iface, m.first, seenDefault)) {
                        auto pos = m_classPos.find(c.name);
                        throw ScriptError("error OS2063: " + c.name + " does not have `" + m.first + "`, which " + iface + " needs",
                                          pos == m_classPos.end() ? 0 : pos->second.first,
                                          pos == m_classPos.end() ? 0 : pos->second.second);
                    }
                }
            }
        }
    }
    std::map<std::string, std::pair<int, int>> m_classPos;   // where each struct's or class's name is written
    // `Shape s = v`, a parameter `Shape s`: v as a value of the interface (__iface_value, design note 156): a struct or
    // class object that does not implement it is OS2062, as natively.
    static ExprPtr InterfaceValue(ExprPtr v, const std::string& iface, int line) {
        auto call = std::make_unique<CallExpr>("__iface_value");
        call->line = line;
        call->args.push_back(std::move(v));
        call->args.push_back(std::make_unique<StringExpr>(iface));
        return call;
    }
    // The interface named by the type of the declaration or parameter at m_pos (`Shape s`, `public Shape s`), or "".
    std::string InterfaceTypeAhead() const {
        std::vector<std::size_t> starts;
        for (std::size_t i = m_pos; m_toks[i].type == Tok::Ident && m_toks[i].line == m_toks[m_pos].line; i = SkipTypeSuffix(i + 1))
            starts.push_back(i);
        if (starts.size() < 2) return "";
        const std::size_t t = starts[starts.size() - 2];
        if (t + 1 != starts.back() || !m_interfaces.count(m_toks[t].text)) return "";
        return m_toks[t].text;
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
    // ---- events' handlers, as natively (design note 237): each event's parameter types and each top-level function's
    // type, spelled as written (`(int, string_view) => void`), read before the file is, so a handler can be checked
    // where it is subscribed (OS2002), a lambda that borrows names cannot be one (OS2064), and an event is named by a
    // name or a field (OS2224).
    std::unordered_map<std::string, std::unordered_map<std::string, std::vector<std::string>>> m_eventTypes;   // owner -> event
    std::set<std::string> m_eventNames;                                       // every event's name (a field's too)
    std::unordered_map<std::string, std::string> m_fnTypes;                   // top-level function -> its type
    // tokens [from, to) as written: a space only between two words (`unsigned int`, `List<int>`)
    std::string SpellTokens(std::size_t from, std::size_t to) const {
        std::string out;
        for (std::size_t i = from; i < to; ++i) {
            if (i > from && m_toks[i].type == Tok::Ident && m_toks[i - 1].type == Tok::Ident) out += ' ';
            out += m_toks[i].type == Tok::Comma ? std::string(", ") : m_toks[i].text;
        }
        return out;
    }
    // The parameters' types of the list that opens at token `open` ('('); `close` gets its ')'. False when one cannot be
    // spelled (a function type, a default value).
    bool ParamTypesAt(std::size_t open, std::vector<std::string>& types, std::size_t& close) const {
        int depth = 0;
        std::size_t start = open + 1;
        bool ok = true;
        for (std::size_t i = open; m_toks[i].type != Tok::End; ++i) {
            const Tok t = m_toks[i].type;
            if (t == Tok::LParen || t == Tok::LBracket || t == Tok::Lt) { ++depth; continue; }
            if ((t == Tok::RParen || t == Tok::RBracket || t == Tok::Gt) && --depth > 0) continue;
            if (t == Tok::Assign || t == Tok::Arrow) ok = false;
            if (depth == 1 && t == Tok::Comma) {
                if (i > start + 1) types.push_back(ParamType(start, i)); else ok = false;
                start = i + 1;
            } else if (depth == 0) {
                if (i > start + 1) types.push_back(ParamType(start, i)); else if (i > start) ok = false;
                close = i;
                return ok;
            }
        }
        return false;
    }
    std::string ParamType(std::size_t from, std::size_t to) const {   // the tokens of `T name` without the name
        while (from + 1 < to && m_toks[from].type == Tok::Ident && (m_toks[from].text == "ref" || m_toks[from].text == "own")) ++from;
        return SpellTokens(from, to - 1);
    }
    void ScanEventTypes() {
        if (!m_scoped) return;
        std::vector<std::string> owners;   // the type (or "") each open '{' belongs to
        std::string pendingType;
        for (std::size_t i = 0; m_toks[i].type != Tok::End; ++i) {
            const Token& t = m_toks[i];
            if (t.type == Tok::LBrace) { owners.push_back(pendingType); pendingType.clear(); continue; }
            if (t.type == Tok::RBrace) { if (!owners.empty()) owners.pop_back(); continue; }
            if ((t.type != Tok::Ident && t.type != Tok::Function) || m_toks[i + 1].type != Tok::Ident) continue;
            if (t.text == "struct" || t.text == "class") { pendingType = m_toks[i + 1].text; continue; }
            const bool atTop = owners.empty(), inType = owners.size() == 1 && !owners[0].empty();
            if (t.text == "event" && (atTop || inType)) {
                m_eventNames.insert(m_toks[i + 1].text);
                std::vector<std::string> types;
                std::size_t close = 0;
                if (m_toks[i + 2].type == Tok::LParen && ParamTypesAt(i + 2, types, close))
                    m_eventTypes[atTop ? std::string() : owners[0]][m_toks[i + 1].text] = types;
            } else if (t.type == Tok::Function && atTop && m_toks[i + 2].type == Tok::LParen) {
                std::vector<std::string> types;
                std::size_t close = 0;
                if (!ParamTypesAt(i + 2, types, close)) continue;
                std::string result = "void";
                std::size_t j = close + 1;
                if (m_toks[j].type == Tok::ResultArrow) {
                    std::size_t k = j + 1;
                    while (m_toks[k].type != Tok::LBrace && m_toks[k].type != Tok::End && m_toks[k].line == m_toks[j].line) ++k;
                    result = SpellTokens(j + 1, k);
                    j = k;
                }
                if (m_toks[j].type == Tok::Ident && m_toks[j].text == "throws") continue;   // not checked here
                std::string spelled = "(";
                for (std::size_t q = 0; q < types.size(); ++q) spelled += (q ? ", " : "") + types[q];
                m_fnTypes[m_toks[i + 1].text] = spelled + ") => " + result;
            }
        }
    }
    // The handler `value` given to an event with these parameter types (`E += value`, natively Check.cpp's events):
    // a function of the file must have the event's type (OS2002); a lambda that is not `own` and uses names of the code
    // around it borrows them, and an event keeps its handlers longer (OS2064).
    void CheckHandler(const std::vector<std::string>* types, const Expr* value, const Token& at) const {
        std::string want = "(";
        for (std::size_t q = 0; types && q < types->size(); ++q) want += (q ? ", " : "") + (*types)[q];
        want += ") => void";
        if (const auto* v = dynamic_cast<const VarExpr*>(value); v && types && !v->dotted && !SeenLine(v->n)) {
            auto f = m_fnTypes.find(v->n);
            if (f == m_fnTypes.end()) return;
            if (f->second != want)
                throw ScriptError("error OS2002: expected " + want + ", found " + f->second, at.line, at.column);
        }
        // a local that holds a lambda (design note 241): it moves into the event, so it may borrow nothing, and its
        // parameters, when written with types, are the event's
        if (const auto* v = dynamic_cast<const VarExpr*>(value); v && !v->dotted) {
            const NameInfo* ni = SeenInfo(v->n);
            auto lv = ni ? m_lambdaVars.find(v->n + "@" + std::to_string(ni->line)) : m_lambdaVars.end();
            if (lv != m_lambdaVars.end()) {
                auto b = m_lambdaBorrowed.find(lv->second);
                if (!lv->second->owning && b != m_lambdaBorrowed.end() && !b->second.empty())
                    throw ScriptError("error OS2064: `" + v->n + "` holds a lambda that borrows names: it cannot move out of "
                                      "this function's variables (write `own (..) => ..` to keep copies)", at.line, at.column);
                auto ps = m_lambdaParams.find(lv->second);
                if (types && ps != m_lambdaParams.end()) {
                    std::string found = "(";
                    bool typed = true;
                    for (std::size_t q = 0; q < ps->second.size(); ++q) {
                        typed = typed && !ps->second[q].type.empty();
                        found += (q ? ", " : "") + ps->second[q].type;
                    }
                    if (typed && found + ") => void" != want)
                        throw ScriptError("error OS2002: expected " + want + ", found " + found + ") => void", at.line, at.column);
                }
            }
        }
        // a lambda written here: as many parameters as the event gives, each written type the event's (design note 241)
        if (const auto* l = dynamic_cast<const LambdaExpr*>(value); l && types) {
            auto ps = m_lambdaParams.find(l);
            if (ps != m_lambdaParams.end()) {
                if (ps->second.size() != types->size())
                    throw ScriptError("error OS2002: expected " + want + ", found a lambda with " + std::to_string(ps->second.size()) +
                                      " parameter" + (ps->second.size() == 1 ? "" : "s"), l->line ? l->line : at.line,
                                      l->column ? l->column : at.column);
                for (std::size_t q = 0; q < ps->second.size(); ++q)
                    if (!ps->second[q].type.empty() && ps->second[q].type != (*types)[q])
                        throw ScriptError("error OS2002: expected " + (*types)[q] + " for `" + ps->second[q].name + "`, found " +
                                          ps->second[q].type, ps->second[q].line, ps->second[q].column);
            }
        }
        if (const auto* l = dynamic_cast<const LambdaExpr*>(value); l && !l->owning) {
            auto b = m_lambdaBorrowed.find(l);
            if (b != m_lambdaBorrowed.end() && !b->second.empty())
                throw ScriptError("error OS2064: this lambda borrows `" + b->second.front() + "`: it can only be passed to a "
                                  "parameter or kept in a local variable, not kept longer (write `own (..) => ..` to keep "
                                  "copies)", at.line, at.column);
        }
    }
    // `a.Load(sync.Order.Release)`, `a.Store(v, sync.Order.Acquire)`: an order written as a constant that the operation
    // cannot take is OS2086 while reading, as natively (okay.sync; design note 239). Another order is checked when it runs.
    void CheckAtomicOrder(const std::string& name, const CallExpr& call, const std::vector<Token>& starts) const {
        const std::size_t dot = name.rfind('.');
        if (dot == std::string::npos) return;
        const std::string m = name.substr(dot + 1);
        const bool load = m == "Load" && call.args.size() == 1, store = m == "Store" && call.args.size() == 2;
        if (!load && !store) return;
        const auto* v = dynamic_cast<const VarExpr*>(call.args.back().get());
        const std::size_t at = call.args.size() - 1;
        if (!v || at >= starts.size()) return;
        const std::size_t o = v->n.rfind("Order.");
        if (o == std::string::npos || (o > 0 && v->n[o - 1] != '.')) return;
        const std::string c = v->n.substr(o + 6);
        if (load && (c == "Release" || c == "AcqRel"))
            throw ScriptError("error OS2086: an Atomic load cannot take Order." + c + " (a load only acquires): use "
                              "Order.Acquire, Order.SeqCst or Order.Relaxed", starts[at].line, starts[at].column);
        if (store && (c == "Acquire" || c == "AcqRel"))
            throw ScriptError("error OS2086: an Atomic store cannot take Order." + c + " (a store only releases): use "
                              "Order.Release, Order.SeqCst or Order.Relaxed", starts[at].line, starts[at].column);
    }
    // An event named through something that is no name or field (`Make().Opened`, `doors[0].Opened`): OS2224.
    static bool NamesOrFields(const Expr* e) {
        while (e) {
            if (dynamic_cast<const VarExpr*>(e)) return true;
            const auto* m = dynamic_cast<const MemberExpr*>(e);
            if (!m) return false;
            e = m->obj.get();
        }
        return false;
    }
    // ---- the names a lambda borrows (design note 237): a variable of the code around it that it reads or changes
    struct LambdaBorrows { std::size_t body; std::vector<std::string> names; };
    mutable std::vector<LambdaBorrows> m_borrowing;                                   // the lambdas being read
    std::unordered_map<const Expr*, std::vector<std::string>> m_lambdaBorrowed;      // each lambda read: what it borrows
    // each lambda's parameters as written (design note 241): the type's words ("" when none) and where its name is
    struct LambdaParam { std::string type, name; int line, column; };
    std::unordered_map<const Expr*, std::vector<LambdaParam>> m_lambdaParams;
    std::unordered_map<std::string, const LambdaExpr*> m_lambdaVars;   // "name@line" of a local -> the lambda it holds
    void NoteBorrow(const std::string& name) const {
        for (std::size_t b = m_names.size(); b-- > 0;) {
            bool here = false;
            for (const auto& blk : m_names[b].blocks) if (blk.count(name)) { here = true; break; }
            if (here) {
                if (NameIsConst(name) > 0) return;   // a constant is no variable
                for (LambdaBorrows& l : m_borrowing)
                    if (l.body > b && std::find(l.names.begin(), l.names.end(), name) == l.names.end()) l.names.push_back(name);
                return;
            }
            if (!m_names[b].lambda) return;
        }
    }
    void RefuseModuleFile() {
        const Token& t = m_toks[0];
        const bool module = t.type == Tok::Ident && t.text == "module" && m_toks[1].type == Tok::Ident && m_toks[1].line == t.line;
        if (module && m_scoped) {
            // `okayscript script` runs a module file as `okayscript run` does (design note 242): its variables are module
            // variables its functions see (as an imported file's, design note 237), it holds declarations only
            // (OS2111), and a program's has a `function main()` (OS2014)
            m_pos = 2;
            Match(Tok::Semicolon);
            m_moduleFile = true;
            m_importedModule = true;
            return;
        }
        if (module)
            throw ScriptError("this is a module file (`module " + m_toks[1].text + "`): the script runner can't run it; "
                              "compile it with `okayscript run <file>` or `okayscript build <file>`", t.line, t.column);
    }

    std::vector<StmtPtr> ParseProgram(std::unordered_map<std::string, FunctionDecl>& funcs) {
        RefuseModuleFile();
        ScanEventTypes();
        if (m_aliasError) throw *m_aliasError;
        std::vector<StmtPtr> top;
        ParseMembers(top, funcs);
        if (m_firstTopStatement.line && funcs.count("main"))   // a program file's top level is its main (design note 242)
            throw ScriptError("error OS2110: this file has `function main()` and statements at the top level: put the "
                              "statements inside `main`, or delete `main` (the top-level statements are then the program)",
                              m_firstTopStatement.line, m_firstTopStatement.column);
        if (m_moduleFile && !ParsingImportedModule() && !funcs.count("main"))   // a program's module file runs its main
            throw ScriptError("error OS2014: nothing to run: write statements at the top of the file, or a `function main()`",
                              m_toks[0].line, m_toks[0].column);
        CheckInterfaces();   // design note 156
        if (m_constAsserts.empty()) return top;
        // `const assert` (design note 155): the top-level constants first, then the checks, then the rest
        std::vector<StmtPtr> out;
        for (StmtPtr& st : top)
            if (auto* d = dynamic_cast<VarDeclStmt*>(st.get()); d && (d->kind & KConst)) out.push_back(std::move(st));
        for (StmtPtr& st : m_constAsserts) out.push_back(std::move(st));
        for (StmtPtr& st : top)
            if (st) out.push_back(std::move(st));
        return out;
    }
    // The top level's members to the end; a `defer` there runs when the program's statements end (design note 143).
    void ParseMembers(std::vector<StmtPtr>& out, std::unordered_map<std::string, FunctionDecl>& funcs) {
        while (!Check(Tok::End)) {
            if (m_moduleFile && !DeclarationAhead())
                throw ScriptError("error OS2111: a module file holds declarations only; statements at the top level are for "
                                  "a program file (no `module` line): move this into a function", Peek().line, Peek().column);
            if (m_scoped && !m_moduleFile && !m_importedModule && !m_firstTopStatement.line && m_names.size() == 1 &&
                !TypeOrFunctionAhead())
                m_firstTopStatement = Peek();   // with a `function main()` too: OS2110 (design note 242)
            if (DeferAhead()) {
                auto t = DeferStart();
                const std::size_t usedAt = NoteDeferUses(t->line);
                ParseMembers(t->body, funcs);
                m_deferUsed.resize(usedAt);
                out.push_back(std::move(t));
                return;
            }
            ParseMember(out, funcs);
        }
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
        if (InterfaceAhead()) { ParseInterface(); return; }   // design note 156
        if (AtWhen()) {   // design note 157: the chosen block's members are the file's
            WhenChain([&] { while (!Check(Tok::RBrace) && !Check(Tok::End)) ParseMember(top, funcs); });
            return;
        }
        if (AtRepeat() || ConstAssertAhead()) { top.push_back(ParseStatement()); return; }   // not read as a function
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
            if (const Token& nt = m_toks[m_pos + 1]; m_scoped && funcs.count(nt.text))   // no overloading (design note 147)
                throw ScriptError("error OS2004: `" + nt.text + "` is already defined (line " +
                                  std::to_string(funcs[nt.text].line) + ")", nt.line, nt.column);
            const int fl = Peek().line; std::string name; FunctionDecl decl = ParseFunction(name);
            decl.name = name; decl.line = fl; funcs[name] = std::move(decl);
        } else if (!IsEventDeclAhead() && (IsTypedFunctionAhead() || IsBareFunctionAhead())) {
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
        static const std::set<std::string> kStatementWords = {"foreach", "do", "switch", "try", "catch", "throw", "finally",
                                                              "match"};   // `match (x) { }` (design note 138)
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

    // The words before `enum`, `class` or `struct` are on its line: `import okay.math` on the line above is a
    // statement of its own, not a modifier (design note 233: such an import was dropped).
    bool IsEnumAhead() const {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && m_toks[i].line == m_toks[m_pos].line) {
            if (m_toks[i].text == "enum") return m_toks[i + 1].type == Tok::Ident;
            ++i;
        }
        return false;
    }
    // A run of identifiers containing "class" (e.g. `public class Foo`).
    bool IsClassAhead() const {
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && m_toks[i].line == m_toks[m_pos].line) {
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
        m_nextFnName = nameOut;   // a method named Get may have a `ref` result (design note 197)
        if (Check(Tok::Lt)) {   // `function Max<T: Ordered>(..)` (design note 153)
            auto tps = ParseTypeParams();
            return ParseParamsAndBody(true, true, &tps);
        }
        return ParseParamsAndBody(true, true);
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
        if (m_scoped && Check(Tok::LParen) && Peek().line == arrow.line) {   // `-> (long, long)`: a tuple (design note 217)
            std::size_t j = m_pos;
            bool comma = false;
            for (int depth = 0; m_toks[j].type != Tok::End; ++j) {
                if (m_toks[j].type == Tok::LParen) ++depth;
                else if (m_toks[j].type == Tok::RParen && --depth == 0) break;
                else if (m_toks[j].type == Tok::Comma && depth == 1) comma = true;
            }
            if (comma && m_toks[j].type == Tok::RParen && m_toks[j + 1].type != Tok::Arrow) {
                m_resultTupleNext = TupleTypesAt(m_pos);   // what each `return` gives is made of these (design note 218)
                m_pos = j + 1;
                return KAny;
            }
        }
        // `-> const T[]` (design note 212): a read-only slice; the VM's arrays are the same value either way
        if (Check(Tok::Ident) && Peek().text == "const" && m_toks[m_pos + 1].type == Tok::Ident && m_toks[m_pos + 2].type == Tok::LBracket &&
            m_toks[m_pos + 3].type == Tok::RBracket && Peek().line == arrow.line)
            ++m_pos;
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
        const bool optional = suffix && m_toks[after - 1].type == Tok::Question;   // `-> long?` (design note 138)
        const bool onlyOptional = optional && after == m_pos + 1;
        m_pos = after;
        if (!suffix && word == "dynamic") {   // `-> dynamic`: each `return` makes its value a dynamic (design note 236)
            m_nextResult = kDynamicValue;
            return KAny;
        }
        if (optional) {
            m_nextResult = (unsigned char)(kOptionalItems | (onlyOptional ? TypeKind(word) & 0x0F : KAny));
            return KAny;   // each `return` makes its value the `T?` (ParseStatementInner)
        }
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
                else if (t == Tok::Question && TouchesPrevious(j)) continue;   // `List<long?>` (design note 192)
                else if ((t == Tok::LParen || t == Tok::RParen) && m_scoped) continue;   // `List<(int, long)>` (note 217)
                else if (t != Tok::Ident && t != Tok::Comma && t != Tok::LBracket && t != Tok::RBracket) return i;
            }
            if (depth != 0) return i;
            i = j;
        }
        while (m_toks[i].type == Tok::LBracket) {
            std::size_t j = i + 1;
            while (m_toks[j].type == Tok::Comma) ++j;
            // `int[3] cells`: a fixed-size array type, as natively (the script's list does not keep the size);
            // `double[Stat] stats`: one item per case of a plain enum (design note 154)
            if (j == i + 1 && (m_toks[j].type == Tok::Number || (m_toks[j].type == Tok::Ident && m_enums.count(m_toks[j].text))) &&
                m_toks[j + 1].type == Tok::RBracket)
                ++j;
            if (m_toks[j].type != Tok::RBracket) break;
            i = j + 1;
        }
        // `long? x`, `-> P? {`: a `T?` (design note 138). The '?' touches the type and a name or '{' follows on its line,
        // so `a ? b : c` stays a choice.
        if (m_toks[i].type == Tok::Question && i > 0 && TouchesPrevious(i) &&
            (m_toks[i + 1].type == Tok::Ident || m_toks[i + 1].type == Tok::LBrace) && m_toks[i + 1].line == m_toks[i].line)
            ++i;
        return i;
    }
    // Token i starts where token i - 1 ends, on its line (a name's length is its text's; '>' and ']' are one character).
    bool TouchesPrevious(std::size_t i) const {
        const Token& a = m_toks[i - 1];
        const std::size_t len = a.type == Tok::Ident ? a.text.size() : 1;
        return a.line == m_toks[i].line && (std::size_t)a.column + len == (std::size_t)m_toks[i].column;
    }
    // `long? x`, `P? best`, `unsigned int? n` at m_pos (a declaration or a parameter): its `T?` byte (kOptionalItems
    // plus the kind of T: KAny for a class, a struct or a list), or 0 when the type is no `T?` (design note 138).
    unsigned char OptionalKindAhead() const {
        std::vector<std::size_t> starts, ends;
        for (std::size_t i = m_pos; m_toks[i].type == Tok::Ident && m_toks[i].line == m_toks[m_pos].line;) {
            const std::size_t next = SkipTypeSuffix(i + 1);
            starts.push_back(i);
            ends.push_back(next);
            i = next;
        }
        if (starts.size() < 2) return 0;
        const std::size_t t = starts.size() - 2;
        if (m_toks[ends[t] - 1].type != Tok::Question) return 0;
        if (ends[t] - 1 != starts[t] + 1) return kOptionalItems;   // `List<int>? xs`: no item kind kept
        std::string w = m_toks[starts[t]].text;
        if (t > 0 && ends[t - 1] == starts[t] && (m_toks[starts[t - 1]].text == "signed" || m_toks[starts[t - 1]].text == "unsigned"))
            w = m_toks[starts[t - 1]].text + " " + w;
        return (unsigned char)(kOptionalItems | (TypeKind(w) & 0x0F));
    }
    // `dynamic d`, `public dynamic payload` at m_pos (a declaration, a parameter or a field): okay.dynamic's type, so the
    // value given becomes a dynamic (design note 236; kDynamicValue).
    bool DynamicTypeAhead() const {
        std::vector<std::size_t> starts;
        for (std::size_t i = m_pos; m_toks[i].type == Tok::Ident && m_toks[i].line == m_toks[m_pos].line; i = SkipTypeSuffix(i + 1))
            starts.push_back(i);
        if (starts.size() < 2) return false;
        const std::size_t t = starts[starts.size() - 2];
        return m_toks[t].text == "dynamic" && SkipTypeSuffix(t + 1) == t + 1;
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
    // `ref int n` (design note 139): a named function's or method's parameter the caller lends to be changed
    // (`F(ref x)`). Elsewhere (a local function, a function value, a constructor, an operator) the VM refuses it
    // rather than ignore the word (`ref this` stays). True when the word was read.
    bool RefParameterAhead(bool allowed) {
        if (!Check(Tok::Ident) || Peek().text != "ref") return false;
        const Token& n = m_toks[m_pos + 1];
        if (n.type != Tok::Ident || n.text == "this" || n.line != Peek().line) return false;   // `ref` alone is a name
        if (!allowed)
            throw ScriptError("`ref` parameters are for named functions and methods (`function F(ref long n)`): a local "
                              "function, a function value, a constructor or an operator gets a copy; return the new "
                              "value instead (`n = F(n)`)", Peek().line, Peek().column);
        ++m_pos;
        return true;
    }
    FunctionDecl ParseParamsAndBody(bool result = false, bool refs = false,
                                    std::vector<FunctionDecl::TypeParam>* typeParams = nullptr) {
        FunctionDecl decl;
        const std::string fnName = std::exchange(m_nextFnName, std::string());
        if (typeParams) decl.typeParams = std::move(*typeParams);
        BodyScope names(*this, m_nextBodyLambda);   // its parameters and locals (design note 144)
        m_nextBodyLambda = false;
        Expect(Tok::LParen, "'('");
        if (Check(Tok::Ident) && Peek().text == "ref" && m_toks[m_pos + 1].type == Tok::Ident &&
            m_toks[m_pos + 1].text == "this") {
            decl.refThis = true;   // `ref this`: the method may change its object (design note 134)
            // not a parameter: the arguments are the ones after it (before design note 139 `this` took the first)
            if (m_toks[m_pos + 2].type == Tok::Comma) m_pos += 3;
            else if (m_toks[m_pos + 2].type == Tok::RParen) m_pos += 2;
        } else if (Check(Tok::Ident) && Peek().text == "this" &&
                   (m_toks[m_pos + 1].type == Tok::Comma || m_toks[m_pos + 1].type == Tok::RParen)) {
            // `function Plus(this, V o)`: the native spelling of a method's object, read only (design note 191), in a
            // class, a struct or an interface's default body; not a parameter. Design note 153: before, `(this, long k)`
            // took the call's first argument for `this`, so `b.Plus(4)` ran with k unset and gave a wrong answer.
            m_pos += m_toks[m_pos + 1].type == Tok::Comma ? 2 : 1;
        }
        if (!Check(Tok::RParen)) {
            do {
                // `dt`, `float dt`, `List<int> xs`, `ref int n` — the last identifier is the name.
                SkipFunctionType();   // `(long) => long f`: a function value, kept as it comes (design note 193)
                const bool isRef = RefParameterAhead(refs);   // `ref long n` (design note 139)
                const unsigned char opt = OptionalKindAhead();   // `long? n`: its argument becomes a `T?` (design note 138)
                const bool dynamicParam = !opt && DynamicTypeAhead();   // `dynamic d` (design note 236)
                const unsigned char pk = opt ? (unsigned char)0 : (unsigned char)(DeclKindAhead() & 0x0F);
                const auto item = ItemKindAhead();   // `List<int> xs`: its argument's items (design note 131)
                if (!decl.typeParams.empty()) {   // `T a`, `T[] xs` (design note 153)
                    decl.paramTypeParam.resize(decl.params.size(), -1);
                    decl.paramTypeParam.push_back(ParamTypeParamAt(m_pos, decl.typeParams));
                } else if (!m_classTypeParams.empty()) {   // a constructor's `T x` in `struct Box<T>`: its type argument's
                    decl.paramTypeParam.resize(decl.params.size(), -1);
                    decl.paramTypeParam.push_back(ParamTypeParamAt(m_pos, m_classTypeParams));
                }
                const std::string iface = InterfaceTypeAhead();   // `Shape s` (design note 156)
                const std::size_t typeAt = m_pos;
                CheckSelfType(typeAt, iface);
                const std::string optType = opt && m_scoped ? OptionalTypeAhead() : std::string();
                std::string p = ConsumeIdentRun("parameter");
                const Token pAt = Prev();
                const bool refView = isRef && ViewTypeAt(typeAt, m_pos - 1);
                bool readOnlySlice = false;   // `const T[] xs` (design note 210): its items are only read
                if (m_scoped && m_toks[typeAt].type == Tok::Ident && m_toks[typeAt].text == "const") {
                    for (std::size_t w = typeAt; w + 1 < m_pos; ++w)
                        readOnlySlice = readOnlySlice || (m_toks[w].type == Tok::LBracket && m_toks[w + 1].type == Tok::RBracket);
                    if (readOnlySlice) m_roSliceNames[m_toks[m_pos - 1].text] = Spell(typeAt + 1, m_pos - 3);
                    if (!readOnlySlice)
                        throw ScriptError("error OS2002: `const` before a parameter's type is for a slice (`const T[] xs`, a "
                                          "read-only view of items); a parameter of any other type is already read-only",
                                          m_toks[typeAt].line, m_toks[typeAt].column);
                }
                if (!iface.empty()) {
                    decl.paramIface.resize(decl.params.size());
                    decl.paramIface.push_back(iface);
                }
                if (isRef) {
                    decl.paramRef.resize(decl.params.size());
                    decl.paramRef.push_back(1);
                }
                if (m_scoped && !readOnlySlice && m_pos >= typeAt + 3 && m_toks[m_pos - 2].type == Tok::RBracket &&
                    m_toks[m_pos - 3].type == Tok::LBracket) {   // `long[] xs`: its items may change (design note 212)
                    decl.paramSlice.resize(decl.params.size());
                    decl.paramSlice.push_back(1);
                }
                ExprPtr def;
                if (Match(Tok::Assign)) def = ParseExpression();   // `void Heal(int hp, int bonus = 2)`
                else if (!decl.defaults.empty() && decl.defaults.back())
                    throw ScriptError("parameter '" + p + "' needs a default too (ones with defaults come last)", Peek().line);
                for (const std::string& prev : decl.params)
                    if (prev == p) {
                        if (m_scoped) throw ScriptError("error OS2004: parameter `" + p + "` is already defined", pAt.line, pAt.column);
                        throw ScriptError("parameter '" + p + "' is already in this function", Peek().line);
                    }
                const bool ownedParam = m_toks[typeAt].type == Tok::Ident && m_toks[typeAt].text == "string" &&
                                        m_toks[typeAt + 1].type == Tok::Ident;   // `string s` (design note 227)
                DeclareName(p, pAt.line, pAt.column, true, (refView ? kRefViewParam : 0) | (readOnlySlice ? kReadOnlySlice : 0) |
                            (ownedParam ? kOwnedText : 0) | (dynamicParam ? kDynamicName : CollectionFlag(typeAt)), pk,
                            optType, ClassAt(typeAt));
                SetItemType(p, ItemTypeAt(typeAt));
                decl.params.push_back(p);
                decl.paramKinds.push_back(pk);
                if (const unsigned char items = opt ? opt : dynamicParam ? kDynamicValue : CollectionItems(item.first, item.second)) {
                    decl.paramItems.resize(decl.params.size() - 1);
                    decl.paramItems.push_back(items);
                }
                decl.defaults.push_back(std::move(def));
            } while (Match(Tok::Comma));
        }
        Expect(Tok::RParen, "')'");
        if (!decl.typeParams.empty()) {   // each type parameter's hidden parameter: the type it stands for (note 153)
            decl.paramTypeParam.resize(decl.params.size(), -1);
            for (const auto& tp : decl.typeParams) {
                decl.params.push_back("__tp_" + tp.name);
                decl.paramKinds.push_back(0);
                decl.defaults.emplace_back();
            }
        }
        if (Check(Tok::ResultArrow)) {
            const Token& arrow = m_toks[m_pos++];
            if (!result)
                throw ScriptError("a local function or a function value has no result type in a script file: leave out "
                                  "`-> type` (it returns what its `return` gives)", arrow.line, arrow.column);
            if (Check(Tok::Ident) && Peek().text == "ref" && m_toks[m_pos + 1].type == Tok::Ident &&
                m_toks[m_pos + 1].line == Peek().line) {   // `-> ref T` (design note 197)
                if (fnName != "Get" || m_classNames.empty())
                    throw ScriptError("a `ref` result (`-> ref T`) is not in the script VM yet, except for a `Get` method "
                                      "(the `[ ]` operator's read): return the value, and change the place with a method",
                                      Peek().line, Peek().column);
                decl.refResult = true;   // read as the value it names
                ++m_pos;
            }
            if (Check(Tok::Ident) && m_toks[m_pos + 1].type != Tok::Lt && m_toks[m_pos + 1].type != Tok::LBracket &&
                m_toks[m_pos + 1].type != Tok::Question)
                for (std::size_t k = 0; k < decl.typeParams.size(); ++k)
                    if (decl.typeParams[k].name == Peek().text) decl.resultTypeParam = (signed char)k;
            if (Check(Tok::Ident) && decl.typeParams.empty() && m_toks[m_pos + 1].type != Tok::Lt &&
                m_toks[m_pos + 1].type != Tok::LBracket && m_toks[m_pos + 1].type != Tok::Question)
                for (std::size_t k = 0; k < m_classTypeParams.size(); ++k)   // `-> T` of `struct Box<T>` (design note 213)
                    if (m_classTypeParams[k].name == Peek().text) decl.resultTypeParam = (signed char)k;
            decl.returnKind = ParseResultType(arrow);
        }
        // `throws E` (design note 182): the error type is the native checker's; in the typed model its errors are checked
        // as natively (S-99): what may leave the body
        std::string throwsType;
        if (Check(Tok::Ident) && Peek().text == "throws" && m_toks[m_pos + 1].type == Tok::Ident) {
            throwsType = m_toks[m_pos + 1].text;
            m_pos += 2;
        }
        m_errCtx.push_back({fnName.empty() ? std::string("this function")
                                           : m_classNames.empty() ? fnName : m_classNames.back() + "." + fnName,
                            throwsType, fnName.empty()});
        std::vector<std::vector<std::string>> outerTries;   // a body's `try` sees only its own blocks
        outerTries.swap(m_tryBlocks);
        struct PopErr {
            ParserImpl& p; std::vector<std::vector<std::string>>& outer;
            ~PopErr() { p.m_errCtx.pop_back(); p.m_tryBlocks.swap(outer); }
        } popErr{*this, outerTries};
        {   // the body: `await` is for an async function's body (or the top level), not a plain function's
            struct KeepResult { unsigned char& r; unsigned char v; ~KeepResult() { r = v; } } keepResult{m_resultOptional, m_resultOptional};
            KeepResult keepKind{m_returnKind, m_returnKind};
            m_returnKind = decl.returnKind;   // each `return` gives a value of this type (design note 190)
            std::vector<std::string> outerLoops;   // a body's `break name` sees only its own loops (design note 141)
            outerLoops.swap(m_loopNames);
            struct KeepLoops { std::vector<std::string>& a; std::vector<std::string>& b; ~KeepLoops() { a.swap(b); } } keepLoops{m_loopNames, outerLoops};
            std::vector<std::string> outerTypeParams = m_fnTypeParams;   // a lambda inside sees its function's
            if (!decl.typeParams.empty()) {
                m_fnTypeParams.clear();
                for (const auto& tp : decl.typeParams) m_fnTypeParams.push_back(tp.name);
            }
            struct KeepTypeParams { std::vector<std::string>& a; std::vector<std::string> b; ~KeepTypeParams() { a.swap(b); } }
                keepTypeParams{m_fnTypeParams, std::move(outerTypeParams)};
            std::vector<std::string> outerTuple = std::move(m_resultTuple);   // `-> (long, long)` (design note 218)
            m_resultTuple = std::move(m_resultTupleNext);
            m_resultTupleNext.clear();
            struct KeepTuple { std::vector<std::string>& r; std::vector<std::string> v; ~KeepTuple() { r.swap(v); } }
                keepTuple{m_resultTuple, std::move(outerTuple)};
            m_resultOptional = m_nextResult;   // `-> long?`: each `return` in this body makes a `T?` (design note 138)
            m_nextResult = 0;
            const int savedKind = m_fnKind;
            m_fnKind = m_asyncNext ? 2 : 1;
            decl.isAsync = m_asyncNext;
            m_asyncNext = false;
            struct Restore { int& k; int v; ~Restore() { k = v; } } restore{m_fnKind, savedKind};
            ItemScope items(*this);
            for (std::size_t i = 0; i < decl.params.size(); ++i) {   // a parameter hides an outer variable's type
                const unsigned char pi = i < decl.paramItems.size() ? decl.paramItems[i] : 0;
                m_itemVars.back()[decl.params[i]] = {(unsigned char)((pi & kOptionalItems) ? pi : pi & 0x1F), (pi & 0x20) != 0};
            }
            decl.body = ParseBlock();
        }
        return decl;
    }
    /// `(long, double) => long` before a parameter's name (a function type, as natively; design note 193): stepped
    /// over, as the VM checks a function value's arguments when it is called. Also `own (..) => ..`. Since design note
    /// 196 also before a local's or a field's name (`(long) => long f = ..`). True when one was stepped over.
    bool SkipFunctionType() {
        std::size_t i = m_pos;
        if (Check(Tok::Ident) && Peek().text == "own" && m_toks[i + 1].type == Tok::LParen) ++i;
        if (m_toks[i].type != Tok::LParen) return false;
        std::size_t j = i;
        for (int depth = 0; m_toks[j].type != Tok::End; ++j) {
            if (m_toks[j].type == Tok::LParen) ++depth;
            else if (m_toks[j].type == Tok::RParen && --depth == 0) break;
            else if (m_toks[j].type != Tok::Ident && m_toks[j].type != Tok::Comma && m_toks[j].type != Tok::Lt &&
                     m_toks[j].type != Tok::Gt && m_toks[j].type != Tok::Question && m_toks[j].type != Tok::LParen)
                return false;
        }
        // `(long, bool) p`: a tuple type (T-26, design note 217), a comma inside and the name right after
        if (m_scoped && m_toks[j].type == Tok::RParen && m_toks[j + 1].type == Tok::Ident && m_toks[j + 1].line == m_toks[j].line) {
            bool comma = false;
            for (std::size_t q = i + 1; q < j; ++q) comma = comma || m_toks[q].type == Tok::Comma;
            if (comma) { m_pendingTupleTypes = TupleTypesAt(i); m_pos = j + 1; return true; }
        }
        if (m_toks[j].type != Tok::RParen || m_toks[j + 1].type != Tok::Arrow || m_toks[j + 2].type != Tok::Ident) return false;
        const std::size_t after = SkipTypeSuffix(j + 3);
        if (m_toks[after].type != Tok::Ident) return false;   // the parameter's name follows the result type
        m_pos = after;
        return true;
    }
    /// A declaration of a function type at m_pos: `(long) => long f = ..`, `(long) => long f` (design note 196). Steps
    /// over the type (m_pos at the name) and returns true; else m_pos stays.
    bool FunctionTypeDeclAhead() {
        if (!Check(Tok::LParen) && !(Check(Tok::Ident) && Peek().text == "own")) return false;
        const std::size_t at = m_pos;
        if (!SkipFunctionType()) return false;
        const Token& n = m_toks[m_pos + 1];
        if (n.type == Tok::Assign || n.type == Tok::Semicolon || n.type == Tok::End || n.type == Tok::RBrace ||
            n.line != Peek().line)
            return true;
        m_pos = at;
        return false;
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
        // `okayscript script`: only in an async function, as natively (design note 238); the top level waits with
        // t.Wait(). The engine's rules keep `await` at a script's top level.
        if (m_scoped && m_fnKind != 2)
            throw ScriptError("error OS2202: `await` is only inside an `async function` (elsewhere `t.Wait()` waits for a "
                              "task, and this thread sleeps meanwhile)", w.line, w.column);
        if (m_fnKind == 1)
            throw ScriptError("`await` only works in an `async function` (or at the top level of the script, where it "
                              "runs the tasks until this one ends)", w.line, w.column);
        auto call = std::make_unique<CallExpr>("__await");
        call->line = w.line;
        ExprPtr task = ParseUnary();
        if (auto* c = dynamic_cast<CatchExpr*>(task.get()); c && c->orElse) {   // `await F(x) catch v`: v when the awaited task fails
            call->args.push_back(std::move(c->e));               // (as natively; design note 233)
            call->argNames.push_back("");
            return std::make_unique<CatchExpr>(std::move(call), std::move(c->orElse));
        }
        call->args.push_back(std::move(task));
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
            NoteRead(c->name, line, col + 5);   // a top-level event raised in a function: OS2112 (design note 237)
            auto target = std::make_unique<VarExpr>(c->name);
            target->emitTarget = true;
            out->args.push_back(std::move(target));
            for (auto& a : c->args) out->args.push_back(std::move(a));
        } else if (auto* m = dynamic_cast<MethodCallExpr*>(e.get())) {
            if (m_scoped && !NamesOrFields(m->obj.get()))   // `emit Make().Opened(1)` (design note 237)
                throw ScriptError("error OS2224: `emit` raises an event named by a name or a field (`emit player.Died(5)`)",
                                  line, col + 5);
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
        BlockScope scope(*this);   // its names end with it (design note 144)
        std::vector<StmtPtr> stmts = ParseBlockRest();
        Expect(Tok::RBrace, "'}'");
        return stmts;
    }
    // The statements of a block to its '}'. `defer stmt` (design note 143, as natively): the rest of the block becomes
    // `try { rest } finally { stmt }`, so stmt runs on every way out of the block (its end, `return`, `break`,
    // `continue`, a thrown error), the latest `defer` first.
    std::vector<StmtPtr> ParseBlockRest() {
        std::vector<StmtPtr> stmts;
        while (!Check(Tok::RBrace) && !Check(Tok::End)) {
            if (DeferAhead()) {
                const std::size_t views = m_deferredViews.size();
                auto t = DeferStart();
                const std::size_t usedAt = NoteDeferUses(t->line);
                t->body = ParseBlockRest();
                m_deferUsed.resize(usedAt);
                CheckDeferredViewsSet(t->body, views);
                stmts.push_back(std::move(t));
                break;
            }
            stmts.push_back(ParseStatement());
        }
        return stmts;
    }
    /// A `switch` case's statements to the next `case`, `default` or '}' (a `defer` there runs when the case ends, as
    /// natively; design note 146).
    std::vector<StmtPtr> ParseCaseRest() {
        std::vector<StmtPtr> stmts;
        while (!Check(Tok::RBrace) && !Check(Tok::End) &&
               !(Check(Tok::Ident) && (Peek().text == "case" || Peek().text == "default"))) {
            if (DeferAhead()) {
                const std::size_t views = m_deferredViews.size();
                auto t = DeferStart();
                const std::size_t usedAt = NoteDeferUses(t->line);
                t->body = ParseCaseRest();
                m_deferUsed.resize(usedAt);
                CheckDeferredViewsSet(t->body, views);
                stmts.push_back(std::move(t));
                break;
            }
            stmts.push_back(ParseStatement());
        }
        return stmts;
    }
    bool DeferAhead() const {
        if (!Check(Tok::Ident) || Peek().text != "defer") return false;
        const Token& n = m_toks[m_pos + 1];
        return n.line == Peek().line && (n.type == Tok::Ident || n.type == Tok::LBrace);
    }
    /// `defer stmt` or `defer { .. }` at m_pos: a try whose finally is that code (its body comes next).
    std::unique_ptr<TryStmt> DeferStart() {
        const Token at = Peek();
        ++m_pos;
        auto t = std::make_unique<TryStmt>();
        t->line = at.line;
        t->column = at.column;
        t->hasFinally = true;
        if (!Check(Tok::LBrace)) {   // OS2183 (design note 146, as natively): a statement that would end at once
            if (DeferAhead())
                throw ScriptError("error OS2183: `defer` runs a statement when its block ends: a `defer` of a `defer` "
                                  "would run at once (write both in the block)", Peek().line, Peek().column);
            if (Check(Tok::Var) || IsTypedVarDeclAhead())
                throw ScriptError("error OS2183: `defer` runs a statement when its block ends: a declaration there would "
                                  "end at once (declare it before the `defer`)", Peek().line, Peek().column);
        }
        const std::size_t from = m_pos;
        m_deferInside.push_back({m_names.size() - 1, m_names.back().blocks.size()});
        struct PopInside { std::vector<std::pair<std::size_t, std::size_t>>& v; ~PopInside() { v.pop_back(); } } popInside{m_deferInside};
        t->finallyB = ParseBlockOrStmt();
        CheckDeferLeaves(t->finallyB, 0, {});
        CheckDeferUses(from, m_pos, at);
        return t;
    }
    /// What the `defer` at `at` (its code the tokens from..to) uses, with the typed model on (design note 146, as
    /// natively): a local view or a local holding a lambda is OS2186 (what it looks into may change before the `defer`
    /// runs); a `ref string_view` parameter is kept so that setting it later in the block is OS2185.
    void CheckDeferUses(std::size_t from, std::size_t to, const Token& at) {
        m_lastDeferUses.clear();
        if (!m_scoped) return;
        for (std::size_t i = from; i < to; ++i) {
            if (m_toks[i].type != Tok::Ident || (i > from && m_toks[i - 1].type == Tok::Dot)) continue;
            const std::string& w = m_toks[i].text;
            const std::size_t dot = w.find('.');
            const std::string name = dot == std::string::npos ? w : w.substr(0, dot);
            for (auto r = m_renames.rbegin(); r != m_renames.rend(); ++r)   // a pattern's name (design note 192)
                if (r->first == name) {
                    auto into = m_pointsInto.find(r->second);
                    if (into != m_pointsInto.end())
                        throw ScriptError("error OS2186: this `defer` uses `" + name + "`, which points into `" + into->second +
                                          "`, which may change before the `defer` runs: use the value it stands for (copy it "
                                          "into a variable of its own first)", at.line, at.column);
                    break;
                }
            int flags = 0;
            if (!SeenLine(name, nullptr, &flags)) continue;
            if (flags & kViewLocal)
                throw ScriptError("error OS2186: this `defer` uses `" + name + "`, which is a view (string_view), and what "
                                  "it looks into may change before the `defer` runs: use the value it stands for (copy it "
                                  "into a variable of its own first)", at.line, at.column);
            if (flags & kLambdaLocal)
                throw ScriptError("error OS2186: this `defer` uses `" + name + "`, which holds a lambda that borrows "
                                  "names, which may move before the `defer` runs: use the value it stands for (copy it into "
                                  "a variable of its own first)", at.line, at.column);
            if (std::find(m_lastDeferUses.begin(), m_lastDeferUses.end(), name) == m_lastDeferUses.end())
                m_lastDeferUses.push_back(name);   // a move of it before the block ends is OS2185 (design note 192)
            if ((flags & kRefViewParam) &&
                std::find(m_deferredViews.begin(), m_deferredViews.end(), std::make_pair(name, at.line)) == m_deferredViews.end())
                m_deferredViews.push_back({name, at.line});
        }
    }
    /// The rest of the block after a `defer` (its body `rest`): a `ref string_view` parameter that `defer` uses and
    /// that the rest sets again is OS2185 (design note 146).
    void CheckDeferredViewsSet(const StmtList& rest, std::size_t from) {
        for (std::size_t k = from; k < m_deferredViews.size(); ++k) {
            const auto& dv = m_deferredViews[k];
            std::function<void(const StmtList&)> walk = [&](const StmtList& list) {
                for (const StmtPtr& p : list) {
                    if (!p) continue;
                    const Stmt& st = *p;
                    if (st.kind == StmtKind::Expr)
                        if (auto* a = dynamic_cast<const AssignExpr*>(static_cast<const ExprStmt&>(st).e.get()); a && a->n == dv.first)
                            throw ScriptError("error OS2185: `" + dv.first + "` is used by the `defer` on line " +
                                              std::to_string(dv.second) + ", which runs when its block ends: this view "
                                              "cannot be set to another one before then", st.line, st.column);
                    switch (st.kind) {
                        case StmtKind::If: walk(static_cast<const IfStmt&>(st).thenB); walk(static_cast<const IfStmt&>(st).elseB); break;
                        case StmtKind::While: walk(static_cast<const WhileStmt&>(st).body); break;
                        case StmtKind::DoWhile: walk(static_cast<const DoWhileStmt&>(st).body); break;
                        case StmtKind::For: walk(static_cast<const ForStmt&>(st).body); break;
                        case StmtKind::ForEach: walk(static_cast<const ForEachStmt&>(st).body); break;
                        case StmtKind::Block: walk(static_cast<const BlockStmt&>(st).body); break;
                        case StmtKind::Multi: walk(static_cast<const MultiStmt&>(st).list); break;
                        case StmtKind::Try: {
                            auto& t = static_cast<const TryStmt&>(st);
                            walk(t.body); walk(t.catchB); walk(t.finallyB);
                            break;
                        }
                        case StmtKind::Switch: for (const auto& c : static_cast<const SwitchStmt&>(st).cases) walk(c.body); break;
                        default: break;
                    }
                }
            };
            walk(rest);
        }
        m_deferredViews.resize(from);
    }
    std::vector<std::pair<std::string, int>> m_deferredViews;   // design note 146: (parameter, the `defer`'s line)
    /// A `defer`'s code may not leave it (OS2184, the native message): no `return`, and no `break` or `continue` that is
    /// not inside a loop (or, for `break`, a `switch`) of its own.
    void CheckDeferLeaves(const StmtList& list, int loops, std::vector<std::string> names) const {
        for (const StmtPtr& p : list) {
            if (!p) continue;
            const Stmt& s = *p;
            auto refuse = [&](const char* word) {
                throw ScriptError(std::string("error OS2184: `") + word + "` would leave the `defer`: a `defer` runs while "
                                  "its block is being left, so it cannot leave it itself (it may return, throw or break only "
                                  "inside its own code)", s.line, s.column);
            };
            switch (s.kind) {
                case StmtKind::Return: refuse("return"); break;
                case StmtKind::Break: case StmtKind::Continue: {
                    const bool brk = s.kind == StmtKind::Break;
                    const std::string& label = brk ? static_cast<const BreakStmt&>(s).label : static_cast<const ContinueStmt&>(s).label;
                    const bool inside = label.empty() ? loops > 0 : std::find(names.begin(), names.end(), label) != names.end();
                    if (!inside) refuse(brk ? "break" : "continue");
                    break;
                }
                case StmtKind::If: {
                    auto& i = static_cast<const IfStmt&>(s);
                    CheckDeferLeaves(i.thenB, loops, names);
                    CheckDeferLeaves(i.elseB, loops, names);
                    break;
                }
                case StmtKind::While: case StmtKind::DoWhile: case StmtKind::For: case StmtKind::ForEach: {
                    std::vector<std::string> inner = names;
                    const StmtList* body = nullptr;
                    if (s.kind == StmtKind::While) { body = &static_cast<const WhileStmt&>(s).body; inner.push_back(static_cast<const WhileStmt&>(s).label); }
                    else if (s.kind == StmtKind::DoWhile) { body = &static_cast<const DoWhileStmt&>(s).body; inner.push_back(static_cast<const DoWhileStmt&>(s).label); }
                    else if (s.kind == StmtKind::For) { body = &static_cast<const ForStmt&>(s).body; inner.push_back(static_cast<const ForStmt&>(s).label); }
                    else { body = &static_cast<const ForEachStmt&>(s).body; inner.push_back(static_cast<const ForEachStmt&>(s).label); }
                    CheckDeferLeaves(*body, loops + 1, inner);
                    break;
                }
                case StmtKind::Switch:
                    for (const auto& c : static_cast<const SwitchStmt&>(s).cases) CheckDeferLeaves(c.body, loops + 1, names);
                    break;
                case StmtKind::Block: CheckDeferLeaves(static_cast<const BlockStmt&>(s).body, loops, names); break;
                case StmtKind::Multi: CheckDeferLeaves(static_cast<const MultiStmt&>(s).list, loops, names); break;
                case StmtKind::Try: {
                    auto& t = static_cast<const TryStmt&>(s);
                    CheckDeferLeaves(t.body, loops, names);
                    CheckDeferLeaves(t.catchB, loops, names);
                    CheckDeferLeaves(t.finallyB, loops, names);
                    break;
                }
                default: break;
            }
        }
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
            else if ((w == "signed" || w == "unsigned") && r + 2 < run.size() && run[r + 1].second &&
                     TypeKind(w + " " + m_toks[run[r + 1].first].text))
                ++r;   // `unsigned char[] b`, `unsigned long[4] v`: an array, as `long[] xs` is (design note 229)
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
        // `List<long?>`, `Map<string, P?>`: items that are a `T?` (kOptionalListItems with T's kind, design note 192)
        const bool optional = m_toks[i].type == Tok::Question && TouchesPrevious(i);
        if (optional) ++i;
        if (m_toks[i].type != Tok::Gt) return {KAny, w == "Map"};
        if (item == "dynamic" && !optional) return {kDynamicItems, w == "Map"};   // design note 241
        return {(unsigned char)((TypeKind(item) & 0x0F) | (optional ? kOptionalListItems : 0)), w == "Map"};
    }
    // `long[3] cells` / `double[Stat] stats` declared at m_pos (design note 154; T-29): `init` (null: none) as
    // __fixed_array(n, kind, "long[3]"[, init]), n zeros or the n values given; `init` unchanged for any other type.
    ExprPtr FixedArrayInit(ExprPtr init) const {
        std::vector<std::size_t> starts;
        for (std::size_t i = m_pos; m_toks[i].type == Tok::Ident && m_toks[i].line == m_toks[m_pos].line; i = SkipTypeSuffix(i + 1))
            starts.push_back(i);
        if (starts.size() < 2) return init;
        const std::size_t t = starts[starts.size() - 2], name = starts.back();
        // `T[N]`, `T[N][M]`, .. (design note 212: more than one size, each level a fixed array of its own)
        std::vector<double> dims;
        std::vector<std::string> sizes;
        std::size_t j = t + 1;
        for (; j + 2 < name + 1 && m_toks[j].type == Tok::LBracket && m_toks[j + 2].type == Tok::RBracket; j += 3) {
            const Token& size = m_toks[j + 1];
            if (size.type == Tok::Number && !size.isFloat) dims.push_back(size.number);
            else if (size.type == Tok::Ident && m_enumInfo.count(size.text) && !m_enumInfo.at(size.text).hasData)
                dims.push_back((double)m_enumInfo.at(size.text).cases.size());
            else return init;
            sizes.push_back(size.type == Tok::Number ? std::to_string((long long)size.number) : size.text);
        }
        if (dims.empty() || j != name) return init;
        std::string word = m_toks[t].text;
        if (starts.size() >= 3 && (m_toks[t - 1].text == "unsigned" || m_toks[t - 1].text == "signed") && t - 1 == starts[starts.size() - 3])
            word = m_toks[t - 1].text + " " + word;
        for (std::size_t d = 0; d + 1 < dims.size(); ++d)   // a level of rows made one by one: keep it small
            if (dims[d] > 4096) return init;
        const int line = m_toks[t].line;
        const unsigned char kind = (unsigned char)(TypeKind(word) & 0x0F);
        // level d of the array: __fixed_array(n, kind, "T[n][..]"[, value]); an outer level holds its rows, each made
        // from the row of a literal or as zeros
        std::function<ExprPtr(std::size_t, ExprPtr)> level = [&](std::size_t d, ExprPtr value) -> ExprPtr {
            std::string shown = word;
            for (std::size_t k = d; k < sizes.size(); ++k) shown += "[" + sizes[k] + "]";
            auto call = std::make_unique<CallExpr>("__fixed_array");
            call->line = line;
            call->args.push_back(std::make_unique<NumberExpr>(dims[d]));
            const bool last = d + 1 == dims.size();
            call->args.push_back(std::make_unique<NumberExpr>(last ? (double)kind : 0.0));
            call->args.push_back(std::make_unique<StringExpr>(shown));
            if (last) {
                if (value) call->args.push_back(std::move(value));
                return call;
            }
            auto rows = std::make_unique<ArrayExpr>();
            rows->line = line;
            if (auto* lit = dynamic_cast<ArrayExpr*>(value.get())) {
                for (auto& row : lit->elems) rows->elems.push_back(level(d + 1, std::move(row)));
                call->args.push_back(std::move(rows));
            } else if (value) {
                call->args.push_back(std::move(value));   // another array: copied where it is kept
            } else {
                for (std::size_t r = 0; r < (std::size_t)dims[d]; ++r) rows->elems.push_back(level(d + 1, nullptr));
                call->args.push_back(std::move(rows));
            }
            return call;
        };
        return level(0, std::move(init));
    }
    // `value` for a declaration of `List<T>` or `Map<K, V>` (ItemKindAhead): __typed_items(value, kind, isMap).
    static ExprPtr TypedItemsInit(ExprPtr init, std::pair<unsigned char, bool> item) {
        if (!init || (item.first == KAny && !item.second)) return init;
        if (item.first == kDynamicValue) {   // a `dynamic` (design note 236): __dynamic(value)
            auto call = std::make_unique<CallExpr>("__dynamic");
            call->line = init->line;
            call->args.push_back(std::move(init));
            return call;
        }
        if ((item.first & kOptionalItems) && item.first != kDynamicItems) {   // a `T?` variable (design note 138): __optional(value, kind of T)
            auto call = std::make_unique<CallExpr>("__optional");
            call->line = init->line;
            call->args.push_back(std::move(init));
            call->args.push_back(std::make_unique<NumberExpr>((double)(item.first & 0x0F)));
            return call;
        }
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
        m_classPos[Peek().text] = {Peek().line, Peek().column};   // design note 156
        const std::string name = Expect(Tok::Ident, "class name").text;
        if (Check(Tok::Lt))   // `struct Fixed<T, const long N>` (design note 153): not in the VM yet
            for (std::size_t i = m_pos; i < SkipTypeSuffix(m_pos); ++i)
                if (m_toks[i].type == Tok::Ident && m_toks[i].text == "const" && m_toks[i + 1].type == Tok::Ident)
                    throw ScriptError("a `const` type parameter (`const long N`) is not in the script VM yet: compile the "
                                      "program with `okayscript run`", m_toks[i].line, m_toks[i].column);
        m_pos = SkipTypeSuffix(m_pos);
        m_classNames.push_back(name);   // what `this` is while its members are read (design note 190)
        struct PopClass { std::vector<std::string>& v; ~PopClass() { v.pop_back(); } } popClass{m_classNames};
        if (m_classes.count(name))
            throw ScriptError("there's already a class named '" + name + "'", line);
        UserClass cls;
        cls.name = name;
        cls.isStruct = isStruct;
        if (auto g = m_genericClasses.find(name); g != m_genericClasses.end()) cls.typeParams = g->second;   // note 153
        std::vector<FunctionDecl::TypeParam> classTypeParams;
        for (const std::string& t : cls.typeParams) classTypeParams.push_back({t, "", 0, 0});
        classTypeParams.swap(m_classTypeParams);
        struct KeepClassParams { std::vector<FunctionDecl::TypeParam>& a; std::vector<FunctionDecl::TypeParam>& b; ~KeepClassParams() { a.swap(b); } }
            keepClassParams{m_classTypeParams, classTypeParams};
        if (Match(Tok::Colon)) {   // class Dog : Animal (a plain class it extends); `struct Circle : Shape, Named` (note 156)
            do {
                const std::string b = Expect(Tok::Ident, "base class").text;
                m_pos = SkipTypeSuffix(m_pos);
                if (m_interfaces.count(b) || (m_scoped && IsCoreInterface(b))) { cls.interfaces.push_back(b); continue; }
                if (!cls.base.empty() || !cls.interfaces.empty())
                    throw ScriptError(name + " can extend one class, written first: '" + b + "' is not an interface", line);
                cls.base = b;
                if (!m_userClasses.count(cls.base)) throw ScriptError(name + " can't extend '" + cls.base + "': it is not a class in this file", line);
                if (cls.base == name) throw ScriptError(name + " can't extend itself", line);
            } while (Match(Tok::Comma));
        }
        Expect(Tok::LBrace, "'{'");
        // design note 144: the names its methods declare may not be its fields' (checked once every field is known)
        std::vector<ClassDecl> decls;
        std::unordered_map<std::string, int> fieldLines;
        struct KeepDecls { std::vector<ClassDecl>*& p; std::vector<ClassDecl>* v; ~KeepDecls() { p = v; } } keepDecls{m_classDecls, m_classDecls};
        m_classDecls = &decls;
        auto addField = [&](std::string fname, unsigned char kind, int vis, ExprPtr init, bool isStatic,
                            unsigned char items = 0, int fieldLine = 0) {
            if (!isStatic) fieldLines.emplace(fname, fieldLine);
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
                const int arity = ParseEventParams();
                Match(Tok::Semicolon);
                addField(ename, KAny, pub, EventValue(name + "." + ename, arity), false, 0, Prev().line);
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
                bool modifiersOnly = m_toks[end].type == Tok::LParen;   // `public (long) => long f` (design note 196)
                for (std::size_t i = m_pos; modifiersOnly && i < end; ++i) modifiersOnly = IsModifierWord(m_toks[i].text);
                // on the same line: `public int x` before a next line's `function` is a field (design note 197: the
                // field was dropped, so a struct with a method without `public` had no fields)
                if (idents > 0 && m_toks[end].line == m_toks[m_pos].line &&
                    (m_toks[end].type == Tok::Var || m_toks[end].type == Tok::Function || modifiersOnly)) {
                    for (std::size_t i = m_pos; i < end; ++i) {
                        const std::string& w = m_toks[i].text;
                        if (w == "static") flags |= KStatic;
                        else if (w == "const" || w == "readonly") flags |= KConst;
                    }
                    m_pos = end;
                }
            }
            const bool isStatic = (flags & KStatic) != 0;
            if (flags & KConst)   // `const T[] items`: a read-only slice field (design note 212), not a constant field
                for (std::size_t i = m_pos; m_toks[i].type != Tok::End && m_toks[i].line == Peek().line; ++i)
                    if (m_toks[i].type == Tok::Ident && m_toks[i].text == "const" && m_toks[i + 1].type == Tok::Ident &&
                        m_toks[i + 2].type == Tok::LBracket && m_toks[i + 3].type == Tok::RBracket) {
                        flags = (unsigned char)(flags & ~KConst);
                        break;
                    }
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
                m_classDecls = nullptr;   // a static method has no fields of its own
                md.decl = ParseParamsAndBody();
                m_classDecls = &decls;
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
                    BodyScope names(*this, false);   // design note 144
                    if (acc == "set") AddName("value", Prev().line);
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
            if (!IsEventDeclAhead() && (IsTypedFunctionAhead() || IsBareFunctionAhead())) RefuseOldFunction(name);
            if (Check(Tok::Function)) {
                const Token nameTok = m_toks[m_pos + 1];
                const std::string& nm = nameTok.text;
                if (nm == name || nm == "constructor" || nm == "destructor")
                    throw ScriptError(nm == name ? "error OS2101: " + OldConstructorMessage(nm, false, true)
                                                 : "a " + nm + " is written without `function`: `" + nm + "(...) { ... }`",
                                      nameTok.line, nameTok.column);
                std::string mname;
                m_asyncNext = isAsync;
                if (isStatic) m_classDecls = nullptr;   // a static method has no fields of its own
                FunctionDecl decl = ParseFunction(mname);
                m_classDecls = &decls;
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
                if (cls.methods.count(mname)) {
                    if (m_scoped)   // as natively, at the second one's name (also one an `extend` adds, design note 213)
                        throw ScriptError("error OS2004: `" + mname + "` is already defined in " + name + " (line " +
                                          std::to_string(m_methodLines[name + "." + mname]) + ")", nameTok.line, nameTok.column);
                    throw ScriptError(name + " already has a method named '" + mname + "'", Peek().line);
                }
                m_methodLines[name + "." + mname] = nameTok.line;
                cls.methods.emplace(mname, std::move(md));
                continue;
            }
            if (FunctionTypeDeclAhead()) {   // `public (long) => long apply` (design note 196): a function value
                const int declLine = Peek().line;
                std::string fname = Expect(Tok::Ident, "field name").text;
                ExprPtr init;
                if (Match(Tok::Assign)) init = ParseInitializer(true);
                addField(std::move(fname), KAny, vis, std::move(init), isStatic, 0, declLine);
                Match(Tok::Semicolon);
                continue;
            }
            if (Check(Tok::Var) || IsTypedVarDeclAhead()) {
                const bool isVarWord = Match(Tok::Var);
                const unsigned char opt = isVarWord ? (unsigned char)0 : OptionalKindAhead();   // `public long? best` (note 138)
                const unsigned char kind = !Check(Tok::Ident) ? (unsigned char)KAny : opt ? (unsigned char)(flags & 0xF0) : flags;
                const auto item = isVarWord ? std::make_pair((unsigned char)KAny, false) : ItemKindAhead();
                const bool dynamicField = !isVarWord && !opt && DynamicTypeAhead();   // `dynamic payload` (design note 236)
                const unsigned char items = opt ? opt : dynamicField ? kDynamicValue
                                                      : CollectionItems(item.first, item.second);   // design notes 131, 135 (static too)
                const int declLine = Peek().line;
                signed char typeParam = -1;   // `T v` in `struct Box<T>` (design note 153)
                std::string structType;       // `public Pos at`: a struct's value (design note 224)
                int structCol = 0;
                {
                    int idents = 0;
                    const std::size_t end = ScanIdentRun(m_pos, idents);
                    if (idents >= 2 && m_toks[end - 2].type == Tok::Ident && m_toks[end - 1].type == Tok::Ident) {
                        for (std::size_t k = 0; k < cls.typeParams.size(); ++k)
                            if (cls.typeParams[k] == m_toks[end - 2].text) typeParam = (signed char)k;
                        if (m_scoped && IsStructName(m_toks[end - 2].text)) {
                            structType = m_toks[end - 2].text;
                            structCol = m_toks[end - 1].column;
                        }
                    }
                }
                const std::size_t fieldStart = m_pos;
                std::string fname = ConsumeIdentRun("field name");
                SkipAutoPropertyBody();
                ExprPtr init;
                int initCol = Peek().column;
                if (Match(Tok::Assign)) { initCol = Peek().column; init = ParseInitializer(isVarWord); }
                if (!isVarWord && !opt) {   // `public double[Stat] stats` (design note 154)
                    const std::size_t here = m_pos;
                    m_pos = fieldStart;
                    init = FixedArrayInit(std::move(init));
                    m_pos = here;
                }
                CheckLiteralInit(kind, fname, init.get(), declLine, initCol);
                if (!structType.empty()) m_structFields.push_back({name, fname, structType, declLine, structCol});
                if (!init && dynamicField) init = CallOf("__dynamic", declLine);   // null, as natively (design note 236)
                if (!init && !opt && !isVarWord && !structType.empty()) {   // natively zeroed: the struct's own zero value
                    auto make = std::make_unique<NewExpr>(structType);
                    make->line = declLine;
                    init = std::move(make);
                }
                addField(std::move(fname), kind, vis, std::move(init), isStatic, items, declLine);
                (isStatic ? cls.staticFields : cls.fields).back().typeParam = typeParam;
                while (Match(Tok::Comma)) {
                    std::string n2 = Expect(Tok::Ident, "field name").text;
                    ExprPtr i2;
                    int col2 = Peek().column;
                    if (Match(Tok::Assign)) { col2 = Peek().column; i2 = ParseExpression(); }
                    CheckLiteralInit(kind, n2, i2.get(), declLine, col2);
                    addField(std::move(n2), kind, vis, std::move(i2), isStatic, items, declLine);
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
        for (const ClassDecl& d : decls) {   // design note 144, the native messages
            auto f = fieldLines.find(d.name);
            if (f == fieldLines.end()) continue;
            throw ScriptError("error OS2004: `" + d.name + "` is already a field of " + name +
                              (d.param ? std::string() : " (line " + std::to_string(f->second) + ")"), d.line, d.column);
        }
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
        // what the statement's patterns and `match` values need first (design note 138); dropped if it fails
        const std::size_t hoistsAt = m_hoists.size(), bindsAt = m_binds.size();
        struct Drop {
            ParserImpl& p; std::size_t h, b; bool done = false;
            ~Drop() { if (!done) { p.m_hoists.resize(h); p.m_binds.resize(b); } }
        } drop{*this, hoistsAt, bindsAt};
        const std::size_t pendingAt = m_pendingCalls.size();
        StmtPtr s = ParseStatementInner();
        CheckFailingCalls(pendingAt);   // a call that can fail, with neither `try` nor `catch` (OS2090, S-99)
        if (m_binds.size() > bindsAt) RefuseBind(m_binds[bindsAt]);   // a pattern's name outside a condition
        drop.done = true;
        if (s && s->line == 0) s->line = line;
        if (s && s->column == 0 && s->line == line) s->column = column;
        if (m_hoists.size() > hoistsAt) {
            auto multi = std::make_unique<MultiStmt>();
            multi->line = line;
            multi->column = column;
            for (std::size_t i = hoistsAt; i < m_hoists.size(); ++i) multi->list.push_back(std::move(m_hoists[i]));
            m_hoists.resize(hoistsAt);
            multi->list.push_back(std::move(s));
            return multi;
        }
        return s;
    }
    StmtPtr ParseStatementInner() {
        if (DeferAhead())   // a `defer` directly in a block is read by ParseBlockRest (design note 146, as natively)
            throw ScriptError("error OS2183: `defer` goes directly in a block (`{ .. }`): here it would run at once",
                              Peek().line, Peek().column);
        // `{ .. }` as a statement is a block, a scope of its own, as natively (design note 192; it was read as a map
        // literal, so a declaration in it was a parse error); `{"key": value}` is still a map
        // `ref var r = xs[i]` (natively a name for a place): not in script files yet; say so instead of a parse error
        if (Check(Tok::Ident) && Peek().text == "ref" && m_toks[m_pos + 1].line == Peek().line &&
            (m_toks[m_pos + 1].type == Tok::Var ||
             (m_toks[m_pos + 1].type == Tok::Ident && m_toks[m_pos + 2].type == Tok::Ident)))
            throw ScriptError("a `ref` local (`ref var r = xs[i]`) is not in script files yet (design note 192): keep a copy "
                              "(`var r = xs[i]`) and write it back (`xs[i] = r`), or run the file with `okayscript run`",
                              Peek().line, Peek().column);
        if (Check(Tok::LBrace) && !(m_toks[m_pos + 1].type == Tok::String && m_toks[m_pos + 2].type == Tok::Colon)) {
            auto b = std::make_unique<BlockStmt>();
            b->line = Peek().line;
            b->column = Peek().column;
            b->body = ParseBlock();
            return b;
        }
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
            // the names of the loops around, so `break name` is checked while reading (design note 141, as natively)
            for (const std::string& l : m_loopNames)
                if (l == name.text)
                    throw ScriptError("error OS2260: a loop around this one is already named `" + name.text +
                                      "`: give this loop another name", name.line, name.column);
            m_loopNames.push_back(name.text);
            struct PopName { std::vector<std::string>& v; ~PopName() { v.pop_back(); } } popName{m_loopNames};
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
        if (ConstAssertAhead()) return ParseConstAssert();   // design note 155
        if (AtWhen()) {   // design note 157
            auto block = std::make_unique<BlockStmt>();
            WhenChain([&] { while (!Check(Tok::RBrace) && !Check(Tok::End)) block->body.push_back(ParseStatement()); });
            return block;
        }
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
            const Token tw = m_toks[m_pos++];
            ExprPtr e = Check(Tok::Semicolon) ? nullptr : ParseExpression();
            Match(Tok::Semicolon);
            if (e && m_scoped)   // an enum case of the file: its error goes where a `try` call's would (S-99)
                if (const KnownTy k = KnownType(e.get()); !k.en.empty()) PassError(k.en, tw.line, tw.column, "`throw`");
            return std::make_unique<ThrowStmt>(std::move(e));
        }
        // try { ... } catch (e) { ... }  (catch clause optional)
        if (Check(Tok::Ident) && Peek().text == "try" && m_toks[m_pos + 1].type == Tok::LBrace) {
            ++m_pos;
            auto st = std::make_unique<TryStmt>();
            {   // its catch types, read ahead: the body's errors are checked against them (S-99)
                std::vector<std::string> types = m_scoped ? CatchTypesAhead(m_pos) : std::vector<std::string>();
                const bool pushed = !types.empty();
                if (pushed) m_tryBlocks.push_back(std::move(types));
                struct Pop { std::vector<std::vector<std::string>>& v; bool on; ~Pop() { if (on) v.pop_back(); } } pop{m_tryBlocks, pushed};
                st->body = ParseBlock();
            }
            if (Check(Tok::Ident) && Peek().text == "catch") {
                ++m_pos;
                st->hasCatch = true;
                std::string firstType;
                const Token firstAt = Prev();
                {
                    BlockScope scope(*this);   // the name of `catch (e)` is seen in its block only
                    if (Match(Tok::LParen)) {            // optional `(e)` binding
                        Match(Tok::Var);
                        if (Check(Tok::Ident)) {
                            st->catchVar = m_toks[m_pos++].text;
                            if (Check(Tok::Ident)) {   // typed
                                firstType = st->catchVar;
                                st->catchVar = m_toks[m_pos++].text;
                                st->typedCatch = true;
                            }
                            DeclareName(st->catchVar, Prev().line, Prev().column);
                        }
                        Expect(Tok::RParen, "')'");
                    }
                    st->catchB = ParseBlock();
                }
                // `catch (A a) { .. } catch (B b) { .. }` (design note 211, as natively): one clause per error type. The
                // try keeps one typed catch of a hidden name; its block picks the clause by the error's enum
                // (__error_of), and an error no clause takes goes on (`throw`)
                // One clause of an enum of the file goes the same way (design note 234): it takes that enum's errors
                // only, as natively, not every error of the VM.
                if (st->typedCatch && ((Check(Tok::Ident) && Peek().text == "catch" && m_toks[m_pos + 1].type == Tok::LParen) ||
                                       (m_scoped && m_enums.count(firstType)))) {
                    struct Clause { std::string type, name; StmtList body; int line; };
                    std::vector<Clause> clauses;
                    clauses.push_back({firstType, st->catchVar, std::move(st->catchB), firstAt.line});
                    while (Check(Tok::Ident) && Peek().text == "catch" && m_toks[m_pos + 1].type == Tok::LParen) {
                        const Token at = m_toks[m_pos++];
                        Expect(Tok::LParen, "'('");
                        BlockScope scope(*this);
                        const Token typeTok = Expect(Tok::Ident, "the error type of the `catch`");
                        const Token nameTok = Expect(Tok::Ident, "a name for the error");
                        for (const Clause& c : clauses)
                            if (c.type == typeTok.text && m_scoped)
                                throw ScriptError("error OS2004: this `try` already has a `catch` for " + typeTok.text +
                                                  ": one clause per error type", typeTok.line, typeTok.column);
                        DeclareName(nameTok.text, nameTok.line, nameTok.column);
                        Expect(Tok::RParen, "')'");
                        StmtList body = ParseBlock();
                        clauses.push_back({typeTok.text, nameTok.text, std::move(body), at.line});
                    }
                    static std::atomic<int> caughtIds{0};
                    const std::string hidden = "__caught" + std::to_string(caughtIds.fetch_add(1));
                    StmtList chain;
                    {   // an error of the VM itself (not a thrown value) goes on as it was (__rethrow_error)
                        auto again = std::make_unique<CallExpr>("__rethrow_error");
                        again->line = clauses.back().line;
                        again->args.push_back(std::make_unique<VarExpr>(hidden));
                        again->argNames.push_back(std::string());
                        auto st2 = std::make_unique<ExprStmt>(std::move(again));
                        st2->line = clauses.back().line;
                        chain.push_back(std::move(st2));
                        auto rethrow = std::make_unique<ThrowStmt>(std::make_unique<VarExpr>(hidden));
                        rethrow->line = clauses.back().line;
                        chain.push_back(std::move(rethrow));
                    }
                    for (std::size_t k = clauses.size(); k-- > 0;) {
                        Clause& c = clauses[k];
                        auto test = std::make_unique<CallExpr>("__error_of");
                        test->line = c.line;
                        test->args.push_back(std::make_unique<VarExpr>(hidden));
                        test->args.push_back(std::make_unique<StringExpr>(m_enums.count(c.type) ? c.type : std::string()));
                        auto pick = std::make_unique<IfStmt>();
                        pick->line = c.line;
                        pick->cond = std::move(test);
                        auto bind = std::make_unique<VarDeclStmt>(c.name, std::make_unique<VarExpr>(hidden));
                        bind->line = c.line;
                        pick->thenB.push_back(std::move(bind));
                        auto block = std::make_unique<BlockStmt>();
                        block->line = c.line;
                        block->body = std::move(c.body);
                        pick->thenB.push_back(std::move(block));
                        pick->elseB = std::move(chain);
                        chain.clear();
                        chain.push_back(std::move(pick));
                    }
                    st->catchVar = hidden;
                    st->catchB = std::move(chain);
                }
            }
            if (Check(Tok::Ident) && Peek().text == "finally") {
                ++m_pos;
                st->hasFinally = true;
                st->finallyB = ParseBlock();
                // natively `finally` is a `defer` of its block (design note 212): it may not leave it (OS2184)
                if (m_scoped) CheckDeferLeaves(st->finallyB, 0, {});
            }
            return st;
        }
        // `import okay.async`: the native compiler's async library, which the VM has built in (nothing to load); in
        // `okayscript script` a library module too (Delay, Offload; design note 233).
        // `import okay.math` is a library module the VM has (below); its constraint names (math.Number, math.Integer,
        // math.Floating) for generics are read from the file before (design note 153).
        if (!m_scoped && Check(Tok::Ident) && Peek().text == "import" && m_toks[m_pos + 1].type == Tok::Ident &&
            m_toks[m_pos + 1].text == "okay.async" &&
            m_toks[m_pos + 1].line == Peek().line) {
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
        if (Check(Tok::Var) && (m_toks[m_pos + 1].type == Tok::LBracket || m_toks[m_pos + 1].type == Tok::LBrace ||
                                (m_scoped && m_toks[m_pos + 1].type == Tok::LParen && m_toks[m_pos + 2].type == Tok::Ident &&
                                 (m_toks[m_pos + 3].type == Tok::Comma || m_toks[m_pos + 3].type == Tok::RParen)))) {
            ++m_pos;   // `var (a, b) = t` unpacks a tuple (`_` skips an item; design note 217)
            return ParseDestructure(true);
        }
        if (Check(Tok::LBracket) && IsDestructureAssignAhead()) return ParseDestructure(false);
        // C#-style: foreach (var item in collection) { ... }
        if (Check(Tok::Ident) && Peek().text == "foreach") {
            const int loopLine = Peek().line;
            ++m_pos;
            Expect(Tok::LParen, "'('");
            Match(Tok::Var);
            if ((Check(Tok::LBracket) || Check(Tok::LBrace)) && IsUnpackLoopAhead()) return ParseUnpackLoop(true);
            if (m_scoped && Check(Tok::Ident) && m_toks[m_pos + 1].type == Tok::Comma) return ParseNamesLoop();
            const bool kvType = Check(Tok::Ident) && Peek().text == "KeyValuePair";
            std::string var = ConsumeIdentRun("loop variable");   // `var x`, `int x`, `KeyValuePair<K, V> kv`
            const Token varAt = Prev();
            Expect(Tok::In, "'in'");
            auto fe = std::make_unique<ForEachStmt>();
            fe->var = var;
            BlockScope scope(*this);   // the loop's name is seen in its body only (design note 144)
            CheckNewName(var, varAt.line, varAt.column);
            ParseLoopSource(*fe);   // a collection, or a range `a..b`
            AddName(var, varAt.line);
            Expect(Tok::RParen, "')'");
            // Over a dictionary, items are {Key, Value} pairs when the loop says so
            // (KeyValuePair<K, V> kv, or kv.Key / kv.Value in the body); otherwise
            // the keys, as OkayScript always did.
            const std::size_t bodyStart = m_pos;
            WalkedScope walked(*this, fe->rangeEnd ? nullptr : fe->iterable.get(), loopLine);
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
                BlockScope scope(*this);   // each case is a scope, as natively (design note 144)
                c.body = ParseCaseRest();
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
            DeclareName(name, Prev().line, Prev().column, false, kLambdaLocal);   // its body may call it (design note 144)
            return std::make_unique<VarDeclStmt>(name, LambdaFromFunction());
        }
        if (IsEventDeclAhead()) return ParseEventDecl();
        m_pendingTupleTypes.clear();
        const bool fnTyped = FunctionTypeDeclAhead();   // `(long) => long f = ..` (design note 196): a function value
        const std::vector<std::string> tupleTypes = std::move(m_pendingTupleTypes);   // `(long, bool) p` (note 218)
        m_pendingTupleTypes.clear();
        const bool isVar = fnTyped || Match(Tok::Var);
        if (isVar || IsTypedVarDeclAhead()) {
            // `int x`, `const float y`, `public string name`: the type and const-ness
            // are kept (they're enforced at runtime); the name is the last identifier.
            // `long? x = 5` (design note 138): no number type of its own; its values become a `T?` (__optional)
            const unsigned char opt = isVar ? (unsigned char)0 : OptionalKindAhead();
            const unsigned char kind = isVar ? KAny : opt ? (unsigned char)(DeclKindAhead() & 0xF0) : DeclKindAhead();
            const bool dynamicDecl = !isVar && !opt && DynamicTypeAhead();   // `dynamic d = 5` (design note 236)
            const auto item = isVar ? std::make_pair((unsigned char)KAny, false)
                                    : opt ? std::make_pair(opt, false)
                                    : dynamicDecl ? std::make_pair(kDynamicValue, false) : ItemKindAhead();
            const int declLine = Peek().line;
            const std::size_t typeAt = m_pos;
            const std::size_t declStart = typeAt;   // `long[3] cells` (design note 154)
            const std::string optType = opt && m_scoped ? OptionalTypeAhead() : std::string();
            const std::string declIface = isVar ? std::string() : InterfaceTypeAhead();   // `Shape s = v` (note 156)
            if (!isVar) CheckSelfType(typeAt, declIface);
            // `T x = v` / `T x` in a generic function: v converted to the type T stands for; T's zero (design note 153)
            const bool ofTypeParam = !isVar && IsFnTypeParam(Peek()) && m_toks[m_pos + 1].type == Tok::Ident &&
                                     m_toks[m_pos + 1].line == Peek().line;
            const std::string typeParam = ofTypeParam ? Peek().text : std::string();
            std::string name = ConsumeIdentRun("variable name");
            const Token nameAt = Prev();
            const bool isView = !isVar && ViewTypeAt(typeAt, m_pos - 1);
            const int owned = !isVar && m_toks[typeAt].type == Tok::Ident && m_toks[typeAt].text == "string" &&
                              SkipTypeSuffix(typeAt + 1) == m_pos - 1 ? kOwnedText : 0;   // `string s` (design note 225)
            CheckNewName(name, nameAt.line, nameAt.column);   // design note 144 (seen after its value)
            SkipAutoPropertyBody();   // public int Lives { get; set; } = 3;
            ExprPtr init;
            int initCol = Peek().column, initLine = Peek().line;
            const bool given = Check(Tok::Assign);
            if (Match(Tok::Assign)) {
                initCol = Peek().column;
                initLine = Peek().line;
                const Token& at = Peek();
                init = ParseInitializer(isVar);
                CheckMoveOut(init.get(), initLine, initCol, dynamicDecl || isVar);   // design note 241
                if (!isVar) LiteralsTakeType(init.get(), (unsigned char)((opt ? opt : kind) & 0x0F));   // note 241
                init = TypedItemsInit(std::move(init), item);
                if (isVar && IsCallOf(init.get(), "__none"))   // natively OS2053: nothing says which `T?`
                    throw ScriptError("error OS2053: `None` alone needs a `T?` where it goes, to say which one: write "
                                      "`T? x = None`, or Optional<T>.None", at.line, at.column);
            } else if (opt) {
                init = std::make_unique<CallExpr>("__none");   // `long? x` starts as None
            } else if (dynamicDecl) {
                init = CallOf("__dynamic", declLine);   // `dynamic d` starts as null, as natively
            }
            // a value whose type the reader knows and cannot go there (design notes 146, 190)
            if (!opt && !isVar && given) CheckValue(kind & 0x0F, init.get(), initLine, initCol);
            if (ofTypeParam) init = TypeParamValue(std::move(init), typeParam, declLine);
            if (!tupleTypes.empty() && init) init = TupleTyped(std::move(init), tupleTypes, initLine, initCol);
            if (!declIface.empty() && init) init = InterfaceValue(std::move(init), declIface, declLine);
            if (auto* from = dynamic_cast<VarExpr*>(init.get()); from && !from->dotted && IsConstArray(from->n)) {
                auto copy = std::make_unique<CallExpr>("__new_list");   // `var t = K`: a copy to change (design note 155)
                copy->line = declLine;
                copy->args.push_back(std::move(init));
                init = std::move(copy);
            }
            bool fixedArray = false;   // `long[3] cells`: its zeros are its value (design note 154)
            if (!isVar && !opt) {
                const std::size_t here = m_pos;
                m_pos = declStart;
                const bool had = init != nullptr;
                init = FixedArrayInit(std::move(init));
                fixedArray = !had && init;
                m_pos = here;
            }
            // `long x`: set before it is read (note 145)
            const bool noValue = (!isVar || fnTyped) && !given && !(kind & KStatic) && !fixedArray && !dynamicDecl;
            CheckLiteralInit(kind, name, init.get(), declLine, initCol);
            NoteItems(name, item, init.get());
            if (kind & KConst) {   // design note 155: what it holds must be known while compiling, as natively
                bool isArray = false;
                for (std::size_t i = declStart; m_toks[i].type == Tok::Ident && i < m_pos; i = SkipTypeSuffix(i + 1))
                    if (m_toks[i + 1].type == Tok::LBracket && m_toks[SkipTypeSuffix(i + 1)].type == Tok::Ident) isArray = true;
                CheckConstValue(name, isArray, init.get(), m_toks[declStart]);
                m_consts.back()[name] = isArray ? 2 : 1;
            } else {
                m_consts.back().erase(name);
            }
            const KnownTy declared = DeclaredType(isVar, opt, kind, optType, typeAt, init.get());
            const int held = isVar ? (declared.dyn ? kDynamicName : 0) : dynamicDecl ? kDynamicName : CollectionFlag(typeAt);
            AddName(name, nameAt.line, (kind & KConst) != 0,
                    (isView ? kViewLocal : 0) | (dynamic_cast<const LambdaExpr*>(init.get()) ? kLambdaLocal : 0) | owned | held,
                    declared.kind, declared.opt, declared.cls);
            if (!isVar) SetItemType(name, ItemTypeAt(typeAt));
            if (auto* lam = dynamic_cast<const LambdaExpr*>(init.get()); lam && m_scoped)   // design note 241
                m_lambdaVars[name + "@" + std::to_string(nameAt.line)] = lam;
            if (!declared.en.empty())
                if (auto f = m_names.back().blocks.back().find(name); f != m_names.back().blocks.back().end()) f->second.en = declared.en;
            auto first = std::make_unique<VarDeclStmt>(name, std::move(init), kind);
            first->noValue = noValue;
            if (!Check(Tok::Comma)) { EndStatement(); return first; }
            auto multi = std::make_unique<MultiStmt>();   // int a = 1, b = 2;
            multi->list.push_back(std::move(first));
            while (Match(Tok::Comma)) {
                std::string n2 = Expect(Tok::Ident, "variable name").text;
                const Token n2At = Prev();
                CheckNewName(n2, n2At.line, n2At.column);
                ExprPtr i2;
                int col2 = Peek().column, line2 = Peek().line;
                if (Match(Tok::Assign)) { col2 = Peek().column; line2 = Peek().line; i2 = TypedItemsInit(ParseExpression(), item); }
                if (!opt && !isVar && i2) CheckValue(kind & 0x0F, i2.get(), line2, col2);
                CheckLiteralInit(kind, n2, i2.get(), declLine, col2);
                NoteItems(n2, item, i2.get());
                const KnownTy declared2 = DeclaredType(isVar, opt, kind, optType, typeAt, i2.get());
                AddName(n2, n2At.line, (kind & KConst) != 0,
                        (isView ? kViewLocal : 0) | (dynamic_cast<const LambdaExpr*>(i2.get()) ? kLambdaLocal : 0) | owned |
                        (isVar ? 0 : dynamicDecl ? kDynamicName : CollectionFlag(typeAt)),
                        declared2.kind, declared2.opt, declared2.cls);
                const bool noValue2 = !i2 && !(kind & KStatic);
                multi->list.push_back(std::make_unique<VarDeclStmt>(n2, std::move(i2), kind));
                static_cast<VarDeclStmt&>(*multi->list.back()).noValue = noValue2;
            }
            Match(Tok::Semicolon);
            return multi;
        }
        if (MatchAhead()) return ParseMatchStatement();   // design note 138
        if (Match(Tok::If)) {
            Expect(Tok::LParen, "'('");
            // `if (x is Has(v) && v > 1)`: v is seen by the condition and the `if` body (design note 138)
            const std::size_t bindsAt = m_binds.size(), renamesAt = m_renames.size();
            const Token condAt = Peek();
            auto cond = ParseExpression();
            TakeBinds(bindsAt, cond.get());
            // a `T?` (design note 146) or a number (147) is not a condition; any value of known type (190)
            CheckValue(KBool, cond.get(), condAt.line, condAt.column);
            Expect(Tok::RParen, "')'");
            auto st = std::make_unique<IfStmt>();
            st->cond = std::move(cond);
            st->thenB = ParseBlockOrStmt();
            m_renames.resize(renamesAt);
            if (Match(Tok::Else)) st->elseB = Check(Tok::If) ? SingleStmt() : ParseBlockOrStmt();
            return st;
        }
        if (Match(Tok::While)) {
            Expect(Tok::LParen, "'('");
            const std::size_t bindsAt = m_binds.size(), renamesAt = m_renames.size();
            const Token condAt = Peek();
            auto cond = ParseExpression();
            TakeBinds(bindsAt, cond.get());
            CheckValue(KBool, cond.get(), condAt.line, condAt.column);
            Expect(Tok::RParen, "')'");
            auto st = std::make_unique<WhileStmt>();
            st->cond = std::move(cond);
            st->body = ParseBlockOrStmt();
            m_renames.resize(renamesAt);
            return st;
        }
        if (Match(Tok::For)) {
            // for [i, x] in enumerate(xs) { ... } / for {name, hp} in players { ... }: each item unpacked
            if ((Check(Tok::LBracket) || Check(Tok::LBrace)) && IsUnpackLoopAhead()) return ParseUnpackLoop(false);
            // foreach form: for x in <array> { ... }
            if (Check(Tok::Ident)) {
                std::size_t save = m_pos;
                const Token varAt = m_toks[m_pos];
                std::string var = m_toks[m_pos++].text;
                if (Match(Tok::In)) {
                    auto fe = std::make_unique<ForEachStmt>();
                    fe->var = var;
                    BlockScope scope(*this);   // design note 144
                    CheckNewName(var, varAt.line, varAt.column);
                    ParseLoopSource(*fe);   // a collection, or a range `a..b` (round E6, as natively)
                    AddName(var, varAt.line);
                    WalkedScope walked(*this, fe->rangeEnd ? nullptr : fe->iterable.get(), varAt.line);
                    fe->body = ParseBlockOrStmt();
                    return fe;
                }
                m_pos = save; // not foreach; fall back to C-style for
            }
            Expect(Tok::LParen, "'('");
            auto st = std::make_unique<ForStmt>();
            BlockScope scope(*this);   // the head's name is seen in the loop only (design note 144)
            // init: a var declaration (var or typed), an expression, or empty.
            if (!Match(Tok::Semicolon)) {
                const bool isVar = Match(Tok::Var);
                if (isVar || IsTypedVarDeclAhead()) {
                    const unsigned char kind = isVar ? (unsigned char)KAny : DeclKindAhead();
                    std::string name = ConsumeIdentRun("variable name");
                    const Token nameAt = Prev();
                    CheckNewName(name, nameAt.line, nameAt.column);
                    ExprPtr in;
                    if (Match(Tok::Assign)) in = ParseExpression();
                    AddName(name, nameAt.line);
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
            const Token valueAt = Peek();
            // the value is on the `return`'s line, as natively (a bare `return` ends the line; design note 191)
            if (!Check(Tok::Semicolon) && !Check(Tok::RBrace) && !Check(Tok::End) && (!m_scoped || Peek().line == Prev().line))
                e = ParseExpression();
            CheckValue(m_returnKind, e.get(), valueAt.line, valueAt.column);   // `-> long` (design note 190)
            CheckMoveOut(e.get(), valueAt.line, valueAt.column, m_resultOptional == kDynamicValue);   // design note 241
            LiteralsTakeType(e.get(), (m_resultOptional & kOptionalItems) && m_resultOptional != kDynamicValue
                                          ? (unsigned char)(m_resultOptional & 0x0F) : m_returnKind);
            if (!m_resultTuple.empty() && e) e = TupleTyped(std::move(e), m_resultTuple, valueAt.line, valueAt.column);
            if (m_resultOptional) e = TypedItemsInit(std::move(e), {m_resultOptional, false});   // `-> long?` (note 138)
            Match(Tok::Semicolon);
            return std::make_unique<ReturnStmt>(std::move(e));
        }
        if (Check(Tok::Break) || Check(Tok::Continue)) {   // `break rows` names the loop (design note 137)
            const Token& w = m_toks[m_pos++];
            std::string label;
            if (Check(Tok::Ident) && Peek().line == w.line) label = m_toks[m_pos++].text;
            if (!label.empty() && std::find(m_loopNames.begin(), m_loopNames.end(), label) == m_loopNames.end())
                throw ScriptError("error OS2260: no loop around this `" + std::string(w.type == Tok::Break ? "break" : "continue") +
                                  "` is named `" + label + "` (a loop is named with `" + label + ": for ..` before it)",
                                  w.line, w.column);
            Match(Tok::Semicolon);
            if (w.type == Tok::Break) { auto b = std::make_unique<BreakStmt>(); b->label = std::move(label); return b; }
            auto c = std::make_unique<ContinueStmt>();
            c->label = std::move(label);
            return c;
        }
        const Token stmtAt = Peek();
        const std::size_t stmtPos = m_pos;
        auto e = TextAppendStatement(ParseExpression(), stmtAt.column, stmtPos);
        PrintLiteralsFit(e.get(), stmtAt);
        EndStatement();
        return std::make_unique<ExprStmt>(std::move(e));
    }
    // `print(123456789012345678)`: natively a whole literal given to `print` is an `int` (L-1, design note 225), so one
    // past int's range is OS2003; `print(123456789012345678 as long)` writes it.
    void PrintLiteralsFit(const Expr* e, const Token& at) const {
        auto* call = dynamic_cast<const CallExpr*>(e);
        if (!m_scoped || !call || call->name != "print") return;
        for (const ExprPtr& x : call->args) {
            const Expr* v = x.get();
            bool negative = false;
            if (auto* u = dynamic_cast<const UnaryExpr*>(v); u && u->op == Tok::Minus) { negative = true; v = u->e.get(); }
            auto* n = dynamic_cast<const NumberExpr*>(v);
            if (!n || !n->isWhole || n->isInt) continue;
            const bool fits = n->wholeFits && (negative ? n->whole <= 2147483648ull : n->whole <= 2147483647ull);
            if (!fits)
                throw ScriptError("error OS2003: " + std::string(negative ? "-" : "") + std::to_string(n->whole) +
                                  " does not fit in int (write `as long` after it)", x->line ? x->line : at.line, at.column);
        }
    }
    // okay.text's string appends as a statement on a `string` in the typed number model (design note 221):
    // `s.AppendI64(v)` is `s += __text_piece("AppendI64", v)` (Append, Push, PushByte, AppendI64, AppendU64,
    // AppendF64, AppendF32, AppendHex, AppendFixed, Reserve), and `s.Clear()` is `s = ""`; on a name or an item.
    ExprPtr TextAppendStatement(ExprPtr e, int column, std::size_t from) {
        if (!m_scoped) return e;
        // the receiver, the method and its arguments: `s.M(..)` on a name is a call of "s.M"; on an item, a method call
        ExprPtr obj;
        std::string method;
        std::vector<ExprPtr>* args = nullptr;
        if (auto* mc = dynamic_cast<MethodCallExpr*>(e.get()); mc && !mc->safe && dynamic_cast<IndexExpr*>(mc->obj.get())) {
            method = mc->name;
            args = &mc->args;
        } else if (auto* c = dynamic_cast<CallExpr*>(e.get()); c && c->name.find('.') != std::string::npos) {
            for (const std::string& n : c->argNames) if (!n.empty()) return e;
            method = c->name.substr(c->name.rfind('.') + 1);
            args = &c->args;
        } else {
            return e;
        }
        static const std::set<std::string> kAppends = {"Append", "Push", "PushByte", "AppendI64", "AppendU64", "AppendF64",
                                                       "AppendF32", "AppendHex", "AppendFixed", "Reserve"};
        const bool clear = method == "Clear" && args->empty();
        if (!clear && !kAppends.count(method)) return e;
        if (auto* mc = dynamic_cast<MethodCallExpr*>(e.get())) {
            if (KnownType(mc->obj.get()).kind != KString) return e;
            obj = std::move(mc->obj);
        } else {
            auto* c = static_cast<CallExpr*>(e.get());
            auto recv = std::make_unique<VarExpr>(c->name.substr(0, c->name.rfind('.')));
            if (KnownType(recv.get()).kind != KString) return e;
            obj = std::move(recv);
        }
        const int line = e->line;
        // `t.Append(t)`, `t.Append(t.Copy().AsStr())`: the text Append adds is lent from t while t is lent to be
        // changed, which natively is OS2049 at the first use of t in the argument (design note 241). The numbers the
        // other appends take are copies (`t.AppendI64(t.Length() as long)` is fine there too).
        if (auto* var = dynamic_cast<VarExpr*>(obj.get()); var && method == "Append")
            for (std::size_t i = from + 1; i < m_pos; ++i) {
                const Token& t = m_toks[i];
                if (t.type == Tok::Ident && (t.text == var->n || t.text.rfind(var->n + ".", 0) == 0))
                    throw ScriptError("error OS2049: `" + var->n + "` is lent to be changed in this call, so it cannot be "
                                      "used again in it", t.line, t.column);
            }
        // each argument as natively: checked while reading where its type is known (`s.AppendI64(2.5)`: OS2002), and
        // converted to the parameter's type when it runs (`s.AppendU64(-1)`: "does not fit")
        static const std::map<std::string, std::vector<const char*>> kParams = {
            {"Push", {"char"}}, {"PushByte", {"unsigned char"}}, {"AppendI64", {"long"}}, {"AppendU64", {"unsigned long"}},
            {"AppendF64", {"double"}}, {"AppendF32", {"float"}}, {"AppendHex", {"unsigned long", "unsigned long", "bool"}},
            {"AppendFixed", {"double", "unsigned long"}}, {"Reserve", {"unsigned long"}}};
        if (auto p = kParams.find(method); p != kParams.end())
            for (std::size_t k = 0; k < args->size() && k < p->second.size(); ++k) {
                ExprPtr& x = (*args)[k];
                CheckValue((unsigned char)(TypeKind(p->second[k]) & 0x0F), x.get(), x->line ? x->line : line, column);
                auto as = std::make_unique<CallExpr>("__tp_as");
                as->line = line;
                as->args.push_back(std::move(x));
                as->args.push_back(std::make_unique<StringExpr>(p->second[k]));
                as->argNames.assign(2, std::string());
                x = std::move(as);
            }
        if (clear) {
            if (auto* var = dynamic_cast<VarExpr*>(obj.get()))
                return std::make_unique<AssignExpr>(var->n, std::make_unique<StringExpr>(std::string()));
            auto* ix = static_cast<IndexExpr*>(obj.get());
            return std::make_unique<IndexAssignExpr>(std::move(ix->arr), std::move(ix->index), std::make_unique<StringExpr>(std::string()));
        }
        auto piece = std::make_unique<CallExpr>("__text_piece");
        piece->line = line;
        piece->args.push_back(std::make_unique<StringExpr>(method));
        for (ExprPtr& x : *args) piece->args.push_back(std::move(x));
        piece->argNames.assign(piece->args.size(), std::string());
        return CompoundAssign(std::move(obj), Tok::Plus, std::move(piece));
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
        const bool saved = m_rangeHead, savedSource = m_loopSource;
        m_rangeHead = true;
        m_loopSource = true;
        ExprPtr lo;
        try {
            lo = ParseExpression();
        } catch (...) {
            m_rangeHead = saved;
            m_loopSource = savedSource;
            throw;
        }
        m_rangeHead = saved;
        m_loopSource = savedSource;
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
        const Tok close = st.isMap ? Tok::RBrace : Check(Tok::LParen) ? Tok::RParen : Tok::RBracket;
        ++m_pos;   // '[' or '{'
        while (!Check(close)) {
            std::string key = Expect(Tok::Ident, "a name to unpack into").text;
            if (key.find('.') != std::string::npos) throw ScriptError("can't unpack into '" + key + "': use a plain name", Prev().line, Prev().column);
            std::string name = key;
            if (st.isMap && Match(Tok::Colon)) name = Expect(Tok::Ident, "a name after ':'").text;   // {x: px}
            if (!st.isMap && name == "_") name.clear();
            for (auto& prev : st.names)
                if (!name.empty() && prev == name) throw ScriptError("'" + name + "' is unpacked twice", Prev().line, Prev().column);
            if (st.declare) DeclareName(name, Prev().line, Prev().column);   // design note 144
            st.names.push_back(name);
            if (st.isMap) st.keys.push_back(key);
            if (!Match(Tok::Comma)) break;
        }
        Expect(close, st.isMap ? "'}'" : close == Tok::RParen ? "')'" : "']'");
        if (st.names.empty()) throw ScriptError("nothing to unpack", Peek().line, Peek().column);
    }
    // The rest of `for [a, b] in xs body` (or `foreach (var [a, b] in xs) body` when `paren`): a loop over a hidden
    // variable whose body starts by unpacking it (`var [a, b] = item`).
    StmtPtr ParseUnpackLoop(bool paren) {
        BlockScope scope(*this);   // the names are seen in the loop only (design note 144)
        auto un = std::make_unique<DestructureStmt>();
        un->declare = true;
        un->line = Peek().line;
        ParseUnpackNames(*un);
        Expect(Tok::In, "'in'");
        auto fe = std::make_unique<ForEachStmt>();
        fe->var = "__item" + std::to_string(m_unpackLoops++);
        fe->iterable = ParseExpression();
        if (paren) Expect(Tok::RParen, "')'");
        WalkedScope walked(*this, fe->iterable.get(), un->line);
        un->init = std::make_unique<VarExpr>(fe->var);
        fe->body.push_back(std::move(un));
        for (auto& st : ParseBlockOrStmt()) fe->body.push_back(std::move(st));
        return fe;
    }
    // The rest of `foreach (a, b in x) body` (m_pos at a), as natively (design note 231): a Map's keys and values, or a
    // query that gives two values or more per turn (`xs.Indexed()`); each turn's tuple unpacked into the names, which
    // the loop's body can read and not change. A count that differs is OS2163 (natively while compiling).
    StmtPtr ParseNamesLoop() {
        BlockScope scope(*this);
        auto un = std::make_unique<DestructureStmt>();
        un->declare = true;
        un->line = Peek().line;
        un->column = Peek().column;
        std::vector<Token> at;
        do {
            const Token t = Expect(Tok::Ident, "a name for the loop");
            if (t.text.find('.') != std::string::npos) throw ScriptError("parse error: expected a name for the loop, got '" + t.text + "'", t.line, t.column);
            for (const std::string& prev : un->names)
                if (prev == t.text) throw ScriptError("'" + t.text + "' is named twice", t.line, t.column);
            CheckNewName(t.text, t.line, t.column);
            un->names.push_back(t.text);
            at.push_back(t);
        } while (Match(Tok::Comma));
        Expect(Tok::In, "'in'");
        auto fe = std::make_unique<ForEachStmt>();
        fe->line = at[0].line;
        fe->column = at[0].column;
        fe->var = "__item" + std::to_string(m_unpackLoops++);
        auto src = std::make_unique<CallExpr>("__foreach_pairs");
        src->line = at[0].line;
        {
            const bool saved = m_loopSource;
            m_loopSource = true;
            try {
                src->args.push_back(ParseExpression());
            } catch (...) {
                m_loopSource = saved;
                throw;
            }
            m_loopSource = saved;
        }
        src->args.push_back(std::make_unique<NumberExpr>((double)un->names.size()));
        src->argNames.assign(2, std::string());
        fe->iterable = std::move(src);
        Expect(Tok::RParen, "')'");
        for (const Token& t : at) DeclareName(t.text, t.line, t.column);   // seen in the body only
        WalkedScope walked(*this, static_cast<const CallExpr&>(*fe->iterable).args[0].get(), at[0].line);
        auto item = std::make_unique<CallExpr>("__foreach_item");
        item->line = at[0].line;
        item->args.push_back(std::make_unique<VarExpr>(fe->var));
        item->args.push_back(std::make_unique<NumberExpr>((double)un->names.size()));
        item->argNames.assign(2, std::string());
        un->init = std::move(item);
        fe->body.push_back(std::move(un));
        for (auto& st : ParseBlockOrStmt()) fe->body.push_back(std::move(st));
        return fe;
    }
    // Natively a query view is walked where it is written (OS2165): `xs.Keep(f)` must go on to a result
    // (`.Total()`) or be what a foreach walks. The reader refuses one left over at the end of an expression when what
    // it works on is known to be a query (another step, a range, Iterate, a List or Map variable, text); the rest the
    // runtime finds (design note 231).
    static const char* QueryStepOf(const Expr* e, const Expr** recv, std::string* base) {
        if (auto* mc = dynamic_cast<const MethodCallExpr*>(e)) {
            if (recv) *recv = mc->obj.get();
            return mc->name.c_str();
        }
        if (auto* c = dynamic_cast<const CallExpr*>(e)) {
            const std::size_t dot = c->name.rfind('.');
            if (dot == std::string::npos || dot == 0) return nullptr;
            if (base) *base = c->name.substr(0, dot);
            return c->name.c_str() + dot + 1;
        }
        return nullptr;
    }
    bool IsQueryValue(const Expr* e) const {
        const Expr* recv = nullptr;
        std::string base;
        if (auto* c = dynamic_cast<const CallExpr*>(e); c && (c->name == "__query_range" || c->name == "__query_iterate")) return true;
        const char* step = QueryStepOf(e, &recv, &base);
        if (!step) return false;
        const std::string n = step;
        if (!QueryViewStep(n) && !QueryResultStep(n)) return false;
        if (recv) return IsQueryValue(recv) || QuerySourceKnown(recv);
        if (base.find('.') != std::string::npos) return false;
        VarExpr v(base);
        return QuerySourceKnown(&v);
    }
    bool QuerySourceKnown(const Expr* e) const {
        if (auto* v = dynamic_cast<const VarExpr*>(e); v && !v->dotted) {
            const auto items = ItemsOfVar(v->n);
            if (items.first != KAny || items.second) return true;
        }
        const KnownTy k = KnownType(e);
        return k.kind == KString && k.opt.empty();
    }
    // A lambda given to a query step is one expression (`(x) => x.hp > 0`, or a block of one `return`), as natively
    // (OS2164): every step of the chain that ends at e.
    void CheckQueryLambdas(const Expr* e) const {
        while (e) {
            const Expr* recv = nullptr;
            const char* step = QueryStepOf(e, &recv, nullptr);
            if (!step || !(QueryViewStep(step) || QueryResultStep(step)) || !IsQueryValue(e)) return;
            const std::vector<ExprPtr>* args = nullptr;
            if (auto* mc = dynamic_cast<const MethodCallExpr*>(e)) args = &mc->args;
            else if (auto* c = dynamic_cast<const CallExpr*>(e)) args = &c->args;
            for (const ExprPtr& a : *args) {
                auto* lam = dynamic_cast<const LambdaExpr*>(a.get());
                if (!lam) continue;
                auto* ret = lam->body.size() == 1 ? dynamic_cast<const ReturnStmt*>(lam->body[0].get()) : nullptr;
                if (!ret || !ret->e)
                    throw ScriptError(std::string("error OS2164: a lambda given to `") + step + "` is one expression "
                                      "(`(x) => x.hp > 0`): put longer work in a function and call it there (`(x) => "
                                      "Worth(x)`)", lam->line, lam->column ? lam->column : 1);
            }
            e = recv;
        }
    }
    void CheckViewWalked(const Expr* e) const {
        if (!m_scoped) return;
        CheckQueryLambdas(e);
        if (m_loopSource) return;
        const char* step = QueryStepOf(e, nullptr, nullptr);
        if (!step || !QueryViewStep(step) || !IsQueryValue(e)) return;
        throw ScriptError("error OS2165: a query view is walked where it is written: walk it with `foreach (x in ..)`, or "
                          "end it with a result such as `.ToList()`, `.Total()` or `.CountOf()`", e->line, e->line == Prev().line ? Prev().column : 1);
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
        const Token open = Peek();
        ParseUnpackNames(*st);
        Expect(Tok::Assign, "'=' after the names to unpack");
        st->init = ParseExpression();
        if (m_scoped && open.type == Tok::LParen) {   // `var (a, b) = (1, 2, 3)`: as natively (design note 217)
            if (auto* t = dynamic_cast<const CallExpr*>(st->init.get()); t && t->name == "__tuple" && t->args.size() != st->names.size())
                throw ScriptError("error OS2162: this tuple has " + std::to_string(t->args.size()) + " items, and " +
                                  std::to_string(st->names.size()) + " names are given", open.line, open.column + 1);
            // a tuple from a call or a variable: its count checked when it is unpacked (design note 218)
            auto check = std::make_unique<CallExpr>("__unpack_tuple");
            check->line = open.line;
            check->args.push_back(std::move(st->init));
            check->args.push_back(std::make_unique<NumberExpr>((double)st->names.size()));
            check->argNames.assign(2, std::string());
            st->init = std::move(check);
        }
        Match(Tok::Semicolon);
        return st;
    }

    std::vector<StmtPtr> SingleStmt() {
        BlockScope scope(*this);   // a body without braces is a scope too, as natively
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
        m_nextBodyLambda = true;   // it sees the names around it (design note 144)
        const Token at = Prev();   // `function` (a value) or the local function's name
        FunctionDecl d = ParseParamsAndBody();
        auto lam = std::make_unique<LambdaExpr>();
        lam->line = at.line;
        lam->column = at.column;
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
        if (after == Tok::LParen && idents == 1 && m_toks[end].line == m_toks[i].line) return true;   // `event Died(int n)`
        return after == Tok::Semicolon || after == Tok::RBrace || after == Tok::End || m_toks[end].line != m_toks[i].line;
    }
    // `(T a, U b)` after an event's name, as natively (design note 73; the VM's events have them since design note
    // 232): how many values its handlers get (-1 when the event has no list: any count). No `ref` or `own` (OS2222),
    // no result (OS2223).
    int ParseEventParams() {
        if (!Check(Tok::LParen)) return -1;
        ++m_pos;
        int count = 0, depth = 0;
        bool any = false;
        while (!Check(Tok::End) && !(depth == 0 && Check(Tok::RParen))) {
            const Token& t = Peek();
            if (t.type == Tok::LParen || t.type == Tok::Lt || t.type == Tok::LBracket) ++depth;
            if (t.type == Tok::RParen || t.type == Tok::Gt || t.type == Tok::RBracket) --depth;
            if (t.type == Tok::Ident && (t.text == "ref" || t.text == "own") && m_scoped)
                throw ScriptError("error OS2222: an event's parameters are read only: its handlers get the values lent (no "
                                  "`ref`)", t.line, t.column);
            if (depth == 0 && t.type == Tok::Comma) ++count;
            any = true;
            ++m_pos;
        }
        Expect(Tok::RParen, "')'");
        if (Check(Tok::ResultArrow) && m_scoped)
            throw ScriptError("error OS2223: an event gives no result: its handlers return nothing (`event Asked(..)` with "
                              "no `->`)", Peek().line, Peek().column);
        return any ? count + 1 : 0;
    }
    // The value an event starts as: {"__event": name, "__subs": [], "__arity": n} (the handlers and their numbers are
    // kept in it; detail/Eval.ipp's events).
    static std::unique_ptr<MapExpr> EventValue(const std::string& name, int arity) {
        auto ev = std::make_unique<MapExpr>();
        ev->keys.push_back("__event");
        ev->values.push_back(std::make_unique<StringExpr>(name));
        ev->keys.push_back("__subs");
        ev->values.push_back(std::make_unique<ArrayExpr>());
        if (arity >= 0) {
            ev->keys.push_back("__arity");
            ev->values.push_back(std::make_unique<NumberExpr>((double)arity));
        }
        return ev;
    }
    StmtPtr ParseEventDecl() {
        while (Peek().text != "event") ++m_pos;
        ++m_pos;
        const int line = Peek().line;
        const std::string name = ConsumeIdentRun("event name");
        if (name.find('.') != std::string::npos)
            throw ScriptError("an event needs a plain name, not '" + name + "'", line, Prev().column);
        DeclareName(name, line, Prev().column);   // design note 144
        const int arity = ParseEventParams();
        Match(Tok::Semicolon);
        std::unique_ptr<MapExpr> ev;
        if (m_scoped) {
            ev = EventValue(name, arity);   // its own list of handlers, as an object's event (design note 232)
        } else {
            ev = std::make_unique<MapExpr>();
            ev->keys.push_back("__event");
            ev->values.push_back(std::make_unique<StringExpr>(name));
        }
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
        struct PlainResult { unsigned char& r; unsigned char v; ~PlainResult() { r = v; } } plainResult{m_resultOptional, m_resultOptional};
        m_resultOptional = 0;   // a lambda's `return` is its own (design note 138)
        PlainResult plainKind{m_returnKind, m_returnKind};
        m_returnKind = 0;
        std::vector<std::string> outerLoops;   // and its loop names (design note 141)
        outerLoops.swap(m_loopNames);
        struct KeepLoops { std::vector<std::string>& a; std::vector<std::string>& b; ~KeepLoops() { a.swap(b); } } keepLoops{m_loopNames, outerLoops};
        auto lam = std::make_unique<LambdaExpr>();
        lam->id = g_nextLambda++;
        lam->line = Peek().line;
        lam->column = Peek().column;
        BodyScope names(*this, true);   // a lambda's names hide none around it (design note 144)
        m_borrowing.push_back({m_names.size() - 1, {}});   // the names it borrows (design note 237)
        struct PopBorrows {
            ParserImpl& p;
            LambdaExpr* lam;
            ~PopBorrows() {
                if (lam) p.m_lambdaBorrowed[lam] = std::move(p.m_borrowing.back().names);
                p.m_borrowing.pop_back();
            }
        } popBorrows{*this, m_scoped ? lam.get() : nullptr};
        std::vector<LambdaParam>& written = m_lambdaParams[lam.get()];   // design note 241
        if (Check(Tok::Ident)) {
            DeclareName(Peek().text, Peek().line, Peek().column, true);
            written.push_back({std::string(), Peek().text, Peek().line, Peek().column});
            lam->params.push_back(m_toks[m_pos++].text);
        } else {
            Expect(Tok::LParen, "'('");
            bool sawDefault = false;
            while (!Check(Tok::RParen)) {
                // `(long n)`, `(List<int> xs)`: kept and checked as a function's parameters are (design note 135)
                const unsigned char opt = OptionalKindAhead();   // `(long? n) =>` (design note 138)
                const unsigned char pk = opt ? (unsigned char)0 : (unsigned char)(DeclKindAhead() & 0x0F);
                const auto item = ItemKindAhead();
                const std::string optType = opt && m_scoped ? OptionalTypeAhead() : std::string();
                const std::size_t typeAt = m_pos;
                std::string p = ConsumeIdentRun("parameter");
                const Token pAt = Prev();
                for (const std::string& prev : lam->params)
                    if (m_scoped && prev == p)
                        throw ScriptError("error OS2004: parameter `" + p + "` is already defined", pAt.line, pAt.column);
                written.push_back({m_pos - 1 > typeAt ? Spell(typeAt, m_pos - 1) : std::string(), p, pAt.line, pAt.column});
                DeclareName(p, pAt.line, pAt.column, true, 0, pk, optType, ClassAt(typeAt));
                if (pk) { lam->paramKinds.resize(lam->params.size()); lam->paramKinds.push_back(pk); }
                if (const unsigned char items = opt ? opt : CollectionItems(item.first, item.second)) {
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
        ItemScope items(*this);
        for (const std::string& p : lam->params) m_itemVars.back()[p] = {(unsigned char)KAny, false};
        if (Check(Tok::LBrace)) lam->body = ParseBlock();
        else {
            const std::size_t hoistsAt = m_hoists.size();   // a `match` value's hidden locals are the lambda's own
            ExprPtr e = ParseExpression();
            for (std::size_t i = hoistsAt; i < m_hoists.size(); ++i) lam->body.push_back(std::move(m_hoists[i]));
            m_hoists.resize(hoistsAt);
            lam->body.push_back(std::make_unique<ReturnStmt>(std::move(e)));
        }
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
        if (m_scoped && Check(Tok::Ident) && Peek().text == "own" && Peek().line == m_toks[m_pos + 1].line) {
            ++m_pos;   // `own (x) => ..`: a lambda that keeps copies of what it uses, as natively (design note 232)
            if (IsLambdaAhead()) {
                ExprPtr lam = ParseLambda();
                if (auto* l = dynamic_cast<LambdaExpr*>(lam.get())) l->owning = true;
                return lam;
            }
            --m_pos;
        }
        const Token targetAt = Peek();
        ExprPtr left = ParseTernary();
        // `K[0] = 5`, `K[i] += 1`, `K[0]++` on a constant array (design note 155): natively OS2022
        if (const VarExpr* k = ConstArrayTarget(left.get()))
            if (ChangeAhead())
                throw ScriptError("error OS2022: `" + k->n + "` is a constant array: its items cannot be changed (copy it "
                                  "into a variable to change the copy: `var t = " + k->n + "`)", targetAt.line, targetAt.column);
        // an item of a read-only slice (`const T[]`: a parameter or a field, design note 212): natively OS2019
        if (!m_walked.empty() && ChangeAhead()) CheckWalkedChange(left.get(), targetAt.line, targetAt.column);   // note 241
        if (const std::string ro = ReadOnlySliceTarget(left.get()); !ro.empty())
            if (ChangeAhead())
                throw ScriptError("error OS2019: the items of a `const " + ro + "[]` cannot be changed: it is a read-only "
                                  "slice (take `" + ro + "[]` to change them)", targetAt.line, targetAt.column);
        if (const Tok bop = BitAssignAhead(); bop != Tok::End) {   // x <<= n is x = x << n (design note 137)
            m_pos += 2;
            return CompoundAssign(std::move(left), bop, ParseAssignment());
        }
        if (const char* w = WrappingAhead(true)) {   // x +%= n is x = x +% n (design note 142); a list item's index once
            const int line = Peek().line;
            const Token opAt = Peek();
            m_pos += 2;
            const Token valueAt = Peek();
            ExprPtr value = ParseAssignment();
            if (m_scoped)   // design note 146, as natively: a float name is OS2012, a float value OS2002
                if (auto* var = dynamic_cast<VarExpr*>(left.get()); var && !var->dotted) {
                    const std::string word = std::string(opAt.type == Tok::Plus ? "+" : opAt.type == Tok::Minus ? "-" : "*") + "%=";
                    const unsigned char lk = KnownKind(left.get()), vk = KnownKind(value.get());
                    if (IsFloatKind(lk))
                        throw ScriptError("error OS2012: `" + word + "` wraps whole numbers, found " + KindWord(lk), var->line, var->column);
                    if (IsWholeKind(lk) && IsFloatKind(vk))
                        throw ScriptError(std::string("error OS2002: expected ") + KindWord(lk) + ", found " + KindWord(vk),
                                          valueAt.line, valueAt.column);
                }
            if (auto* var = dynamic_cast<VarExpr*>(left.get()))
                return std::make_unique<AssignExpr>(var->n, Wrapping(w, VarOf(var->n, line), std::move(value), line));
            if (auto* ix = dynamic_cast<IndexExpr*>(left.get()); ix && dynamic_cast<VarExpr*>(ix->arr.get())) {
                const std::string arr = static_cast<VarExpr*>(ix->arr.get())->n, at = HiddenName("$wrapindex");
                Hoist(at, line);
                auto read = std::make_unique<IndexExpr>(VarOf(arr, line), std::make_unique<AssignExpr>(at, std::move(ix->index)));
                return std::make_unique<IndexAssignExpr>(VarOf(arr, line), VarOf(at, line),   // the index is read last
                                                         Wrapping(w, std::move(read), std::move(value), line));
            }
            throw ScriptError("invalid assignment target", line, Peek().column);
        }
        if (Match(Tok::QuestionQuestionEq)) {
            if (auto* var = dynamic_cast<VarExpr*>(left.get()))
                return std::make_unique<NullishAssignExpr>(var->n, ParseAssignment());
            throw ScriptError("invalid ??=", Peek().line);
        }
        if (Match(Tok::Assign)) {
            const Token valueAt = Peek();
            ExprPtr value = ParseAssignment();
            CheckMoveOut(value.get(), valueAt.line, valueAt.column, KnownType(left.get()).dyn);   // design note 241
            if (const KnownTy to = KnownType(left.get()); to.opt.empty()) LiteralsTakeType(value.get(), to.kind);
            if (auto* var = dynamic_cast<VarExpr*>(left.get())) {
                // a value of known type that cannot go to a name or a field of known type (design notes 146, 190)
                if (const KnownTy target = KnownType(var); target.opt.empty())
                    CheckValue(target.kind, value.get(), valueAt.line, valueAt.column);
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
            const Token valueAt = Peek();
            ExprPtr value = ParseAssignment();
            if (auto* var = dynamic_cast<VarExpr*>(left.get()))   // `x += 2.5` for a long x (design note 190)
                if (const KnownTy target = KnownType(var); target.opt.empty() && target.kind != KChar && target.kind != KBool)
                    CheckValue(target.kind, value.get(), valueAt.line, valueAt.column);
            if (m_scoped && t == Tok::PlusEq) {   // a handler subscribed to an event of the file (design note 237)
                if (auto* var = dynamic_cast<VarExpr*>(left.get()); var && !var->dotted && m_eventNames.count(var->n)) {
                    auto top = m_eventTypes[""].find(var->n);
                    CheckHandler(top != m_eventTypes[""].end() ? &top->second : nullptr, value.get(), valueAt);
                } else if (auto* mem = dynamic_cast<MemberExpr*>(left.get()); mem && m_eventNames.count(mem->name)) {
                    if (!NamesOrFields(mem->obj.get()))
                        throw ScriptError("error OS2224: subscribe to an event through a name or a field (`player.Died += f`)",
                                          targetAt.line, targetAt.column);
                    const KnownTy o = KnownType(mem->obj.get());
                    const std::vector<std::string>* types = nullptr;
                    if (auto c = m_eventTypes.find(o.cls); !o.cls.empty() && c != m_eventTypes.end())
                        if (auto e = c->second.find(mem->name); e != c->second.end()) types = &e->second;
                    CheckHandler(types, value.get(), valueAt);
                } else if (auto* dv = dynamic_cast<VarExpr*>(left.get()); dv && dv->dotted) {
                    const std::size_t dot = dv->n.rfind('.');
                    if (m_eventNames.count(dv->n.substr(dot + 1))) {
                        VarExpr base(dv->n.substr(0, dot));
                        base.dotted = base.n.find('.') != std::string::npos;
                        const KnownTy o = KnownType(&base);
                        const std::vector<std::string>* types = nullptr;
                        if (auto c = m_eventTypes.find(o.cls); !o.cls.empty() && c != m_eventTypes.end())
                            if (auto e = c->second.find(dv->n.substr(dot + 1)); e != c->second.end()) types = &e->second;
                        CheckHandler(types, value.get(), valueAt);
                    }
                }
            }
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
        const Token lAt = Peek();
        ExprPtr l = ParseOr();
        if (Match(Tok::QuestionQuestion)) {
            CountOperator();
            if (m_scoped) {   // `x ?? y` needs a `T?` on its left, as natively (design note 215: one Map Get on both sides)
                const KnownTy k = KnownType(l.get());
                const std::string found = !k.opt.empty() ? std::string() : !k.cls.empty() ? k.cls : !k.en.empty() ? k.en
                                          : k.wholeLit ? "int" : k.floatLit ? "double" : k.textLit ? "string_view"
                                          : k.kind && k.kind != KAny && k.kind != KInt && k.kind != KFloat ? KindWord(k.kind) : "";
                if (!found.empty())
                    throw ScriptError("error OS2002: `??` needs a `T?` on its left (an Optional), found " + found, lAt.line, lAt.column);
            }
            l = std::make_unique<CoalesceExpr>(std::move(l), ParseCoalesce());
        }
        return l;
    }
    ExprPtr ParseOr() {
        const Token lAt = Peek();
        auto l = ParseAnd();
        while (Match(Tok::Or)) {
            CountOperator();
            const Token rAt = Peek();
            auto r = ParseAnd();
            CheckValue(KBool, l.get(), lAt.line, lAt.column);   // design notes 147, 190
            CheckValue(KBool, r.get(), rAt.line, rAt.column);
            l = std::make_unique<LogicalExpr>(Tok::Or, std::move(l), std::move(r));
        }
        return l;
    }
    ExprPtr ParseAnd() {
        const Token lAt = Peek();
        auto l = ParseBitOr();
        while (Match(Tok::And)) {
            CountOperator();
            const Token rAt = Peek();
            auto r = ParseBitOr();
            CheckValue(KBool, l.get(), lAt.line, lAt.column);   // design notes 147, 190
            CheckValue(KBool, r.get(), rAt.line, rAt.column);
            l = std::make_unique<LogicalExpr>(Tok::And, std::move(l), std::move(r));
        }
        return l;
    }
    ExprPtr ParseBitOr() {
        auto l = ParseBitXor();
        while (Check(Tok::BitOr) && BitAssignAhead() == Tok::End) { const Token at = m_toks[m_pos++]; CountOperator(); auto r = ParseBitXor(); l = Bin(Tok::BitOr, at, std::move(l), std::move(r)); }
        return l;
    }
    ExprPtr ParseBitXor() {
        auto l = ParseBitAnd();
        while (Check(Tok::BitXor) && BitAssignAhead() == Tok::End) { const Token at = m_toks[m_pos++]; CountOperator(); auto r = ParseBitAnd(); l = Bin(Tok::BitXor, at, std::move(l), std::move(r)); }
        return l;
    }
    ExprPtr ParseBitAnd() {
        auto l = ParseEquality();
        while (Check(Tok::BitAnd) && BitAssignAhead() == Tok::End) { const Token at = m_toks[m_pos++]; CountOperator(); auto r = ParseEquality(); l = Bin(Tok::BitAnd, at, std::move(l), std::move(r)); }
        return l;
    }
    ExprPtr ParseEquality() {
        auto l = ParseComparison();
        while (Check(Tok::Eq) || Check(Tok::Ne)) { const Token at = m_toks[m_pos++]; CountOperator(); auto r = ParseComparison(); l = Bin(at.type, at, std::move(l), std::move(r)); }
        return l;
    }
    ExprPtr ParseComparison() {
        auto l = ParseShift();
        for (;;) {
            if ((Check(Tok::Lt) || Check(Tok::Gt) || Check(Tok::Le) || Check(Tok::Ge)) && BitAssignAhead() == Tok::End) {
                const Token at = m_toks[m_pos++]; CountOperator();
                auto r = ParseShift();
                l = Bin(at.type, at, std::move(l), std::move(r));
                continue;
            }
            // `value is Type`: a class (or one it extends) or a kind of value (number, string, bool, list, map,
            // function, vector, null). The type word is kept as text for the machine (Tok::Is, BasicRuntime::IsType).
            if (Check(Tok::Ident) && Peek().text == "is" && m_toks[m_pos + 1].type == Tok::Ident &&
                m_toks[m_pos + 1].line == Peek().line) {
                const int line = Peek().line;
                const Token isTok = Peek();
                m_pos += 1;
                if (m_toks[m_pos].text == "Has" && m_toks[m_pos + 1].type == Tok::LParen) {   // `x is Has(v)` (note 138)
                    ++m_pos;
                    CountOperator();
                    l = IsHasPattern(std::move(l), isTok);
                    continue;
                }
                std::string type = m_toks[m_pos].text, builtin;
                const std::size_t typeAt = m_pos;
                const int words = BuiltinTypeAt(m_pos, builtin);   // `is unsigned int`; `is i32` is an error
                if (words) type = builtin;
                m_pos += words ? (std::size_t)words : 1;
                m_pos = SkipTypeSuffix(m_pos);   // `is List<int>`
                CheckTypeWords(typeAt, m_pos);
                CountOperator();
                if (Check(Tok::Ident) && Peek().line == line && (m_userClasses.count(type) || m_interfaces.count(type))) {
                    // `if (s is Square q)` (design note 156, as natively): q is s as a Square, in the condition and what
                    // it guards (a hidden local, as a pattern's name)
                    const Token nameTok = m_toks[m_pos++];
                    const std::string t = HiddenName("$is");
                    Hoist(t, line);
                    ExprPtr test = AndOf(BindOf(t, std::move(l), line),
                                         std::make_unique<BinaryExpr>(Tok::Is, VarOf(t, line), std::make_unique<StringExpr>(type)));
                    Pat bind;
                    bind.k = Pat::K::Bind;
                    bind.name = nameTok.text;
                    bind.line = nameTok.line;
                    bind.column = nameTok.column;
                    auto subject = [&]() { return VarOf(t, line); };
                    auto declare = [&](const std::string& h) { Hoist(h, line); };
                    test = AndOf(std::move(test), PatternTest(bind, subject, declare, line));
                    test->line = line;
                    m_binds.push_back({test.get(), isTok.line, isTok.column});
                    l = std::move(test);
                    continue;
                }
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
            const Token at = Peek();
            m_pos += 2; CountOperator();
            auto r = ParseTerm();
            l = Bin(op, at, std::move(l), std::move(r));
        }
        return l;
    }
    // `a +% b`, `a -% b`, `a *% b` (design note 142, as natively: wrapping at the type's width): '+', '-' or '*' with
    // a '%' touching it (`%=` touching: the assignment `x +%= n`). Gives the builtin's name, or nullptr.
    const char* WrappingAhead(bool assign) const {
        const Tok t = Peek().type;
        if (t != Tok::Plus && t != Tok::Minus && t != Tok::Star) return nullptr;
        const Token& n = m_toks[m_pos + 1];
        if (n.type != (assign ? Tok::PercentEq : Tok::Percent) || !TouchesPrevious(m_pos + 1)) return nullptr;
        return t == Tok::Plus ? "__wrap_add" : t == Tok::Minus ? "__wrap_sub" : "__wrap_mul";
    }
    /// `l op r`, its sides checked first (design note 146).
    ExprPtr Bin(Tok op, const Token& at, ExprPtr l, ExprPtr r) {
        CheckOperands(op, at, l.get(), r.get());
        return std::make_unique<BinaryExpr>(op, std::move(l), std::move(r));
    }
    ExprPtr Wrapping(const char* fn, ExprPtr l, ExprPtr r, int line) {
        auto c = std::make_unique<CallExpr>(fn);
        c->line = line;
        c->args.push_back(std::move(l));
        c->args.push_back(std::move(r));
        return c;
    }
    ExprPtr ParseTerm() {
        auto l = ParseFactor();
        for (;;) {
            if (const char* w = WrappingAhead(false); w && Peek().type != Tok::Star) {
                const Token at = Peek();
                m_pos += 2;
                CountOperator();
                auto r = ParseFactor();
                CheckWrapping(at.type == Tok::Plus ? "+%" : "-%", at, l.get(), r.get());
                l = Wrapping(w, std::move(l), std::move(r), at.line);
                continue;
            }
            if ((Check(Tok::Plus) || Check(Tok::Minus)) && !WrappingAhead(true)) {
                const Token at = m_toks[m_pos++]; CountOperator(); auto r = ParseFactor(); l = Bin(at.type, at, std::move(l), std::move(r));
                continue;
            }
            return l;
        }
    }
    ExprPtr ParseFactor() {
        auto l = ParseAsCast();
        for (;;) {
            if (Check(Tok::Star) && WrappingAhead(false)) {
                const Token at = Peek();
                m_pos += 2;
                CountOperator();
                auto r = ParseAsCast();
                CheckWrapping("*%", at, l.get(), r.get());
                l = Wrapping("__wrap_mul", std::move(l), std::move(r), at.line);
                continue;
            }
            if ((Check(Tok::Star) || Check(Tok::Slash) || Check(Tok::Percent)) && !(Check(Tok::Star) && WrappingAhead(true))) {
                const Token at = m_toks[m_pos++]; CountOperator(); auto r = ParseAsCast(); l = Bin(at.type, at, std::move(l), std::move(r));
                continue;
            }
            return l;
        }
    }
    ExprPtr ParseUnary() {
        // Every nested expression ('(', '-', '!', ...) comes through here: cap the
        // depth so thousands of them are a parse error, not a stack overflow.
        if (m_nesting >= 256) throw ScriptError("parse error: expression nested too deeply", Peek().line, Peek().column);
        struct NestGuard { int& n; explicit NestGuard(int& d) : n(d) { ++n; } ~NestGuard() { --n; } } guard(m_nesting);
        if (Match(Tok::Plus)) return ParseUnary();   // +x is x
        if (Check(Tok::Minus) || Check(Tok::Not) || Check(Tok::BitNot)) {
            const Token at = m_toks[m_pos++];
            ExprPtr e = ParseUnary();
            if (m_scoped) {   // a `T?` is not its item (design note 146, the native messages)
                const std::string opt = KnownOptionalAny(e.get());
                if (at.type == Tok::Not)   // `!n` on a number (design note 147)
                    if (const unsigned char k = KnownKind(e.get()); k && k != KBool && *KindWord(k))
                        throw ScriptError(std::string("error OS2012: `!` needs a bool, found ") + KindWord(k), at.line, at.column);
                if (!opt.empty())
                    throw ScriptError(at.type == Tok::Minus ? "error OS2012: `-` needs a signed integer or a float, found " + opt
                                      : at.type == Tok::Not ? "error OS2012: `!` needs a bool, found " + opt
                                                             : "error OS2012: `~` needs integers, found " + opt, at.line, at.column);
            }
            return std::make_unique<UnaryExpr>(at.type, std::move(e));
        }
        if (AwaitAhead()) return ParseAwait();   // design note 73
        // `try F(x)` (design note 182, as natively): the error F throws goes on to the caller or the `catch` around
        // it, which is what any error does in a script; the word only marks the call
        if (Check(Tok::Ident) && Peek().text == "try" && m_toks[m_pos + 1].line == Peek().line &&
            m_toks[m_pos + 1].type != Tok::LBrace && m_toks[m_pos + 1].type != Tok::End) {
            ++m_pos;
            const Token tw = Peek();   // where the call starts: the native checker's place for these
            ExprPtr x = ParseUnary();
            if (const Callee c = CalleeOf(x.get()); c.known) {   // S-99, as natively
                if (c.err.empty())
                    throw ScriptError("error OS2094: this call cannot fail (its function does not throw): remove `try`",
                                      tw.line, tw.column);
                m_handledCalls.insert(InnerCall(x.get()));
                const std::string into = PassError(c.err, tw.line, tw.column, "`" + c.display + "`");
                if (!into.empty() && m_scoped) {   // the error becomes `into`'s `Case(from E e)` (design note 234)
                    auto conv = std::make_unique<CatchExpr>(std::move(x), nullptr);
                    conv->line = tw.line;
                    conv->fromErr = c.err;
                    conv->fromEnum = into;
                    conv->fromCase = m_fromCase[into][c.err];
                    if (const EnumCase* ec = FindCase(into + "." + conv->fromCase)) conv->fromValue = ec->value;
                    return conv;
                }
            }
            return x;
        }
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
        return MemberPath(std::move(e), Expect(Tok::Ident, "member name").text, safe);
    }
    // `e.a.b` / `e.a.b(args)` for the dotted text `path` ("a.b"), the arguments read here (design note 154: also the
    // members after an enum case, `Color.Green.Name()`).
    ExprPtr MemberPath(ExprPtr e, const std::string& path, bool safe) {
        std::vector<std::string> parts;
        for (std::size_t a = 0, b; a <= path.size(); a = b + 1) {
            b = path.find('.', a); if (b == std::string::npos) b = path.size();
            parts.push_back(path.substr(a, b - a));
        }
        for (std::size_t k = 0; k + 1 < parts.size(); ++k)
            e = std::make_unique<MemberExpr>(std::move(e), parts[k], safe);
        if (Check(Tok::LParen)) {
            const Token nameTok = Prev();
            ++m_pos;
            auto call = std::make_unique<MethodCallExpr>(std::move(e), parts.back(), safe);
            struct NoteAtEnd {   // once its arguments are read (S-99)
                ParserImpl& p; const Expr* e; Token at; bool ok = false;
                ~NoteAtEnd() { if (ok) p.NoteFailingCall(e, at.line, at.column); }
            } note{*this, call.get(), nameTok};
            if (!Check(Tok::RParen)) {
                do { call->args.push_back(ParseExpression()); } while (Match(Tok::Comma));
                // `xs.Add(a)` with a `T?` where a List<T> of a known item type wants a T (design note 146)
                if (auto* lv = dynamic_cast<const VarExpr*>(call->obj.get());
                    m_scoped && lv && !lv->dotted && (parts.back() == "Add" || parts.back() == "Push") && call->args.size() == 1) {
                    const auto items = ItemsOfVar(lv->n);
                    if (!items.second && !(items.first & (kOptionalItems | kOptionalListItems)) && IsExactNumberKind(items.first))
                        CheckNotOptional(items.first, call->args[0].get());
                }
            }
            Expect(Tok::RParen, "')'");
            note.ok = true;
            LendToSlices(call.get(), call->args, nullptr);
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
            if (IsFnTypeParam(m_toks[m_pos + 1])) {   // `v as T` in a generic function (design note 153)
                auto call = std::make_unique<CallExpr>("__tp_cast");
                call->line = Peek().line;
                call->args.push_back(std::move(e));
                call->args.push_back(VarOf("__tp_" + m_toks[m_pos + 1].text, Peek().line));
                m_pos += 2;
                e = std::move(call);
                continue;
            }
            if (const Token& w = m_toks[m_pos + 1];
                w.type == Tok::Ident && (m_userClasses.count(w.text) || m_interfaces.count(w.text))) {
                // `s as Circle` (design note 156, as natively): a `Circle?`, Has(s) when s is one, else None
                const int line = Peek().line;
                const std::string t = HiddenName("$as");
                Hoist(t, line);
                m_pos += 2;
                ExprPtr test = AndOf(BindOf(t, std::move(e), line),
                                     std::make_unique<BinaryExpr>(Tok::Is, VarOf(t, line), std::make_unique<StringExpr>(w.text)));
                auto t2 = std::make_unique<TernaryExpr>(std::move(test), CallOf("__optional", line, VarOf(t, line)),
                                                        CallOf("__none", line));
                t2->line = line;
                e = std::move(t2);
                continue;
            }
            std::string type;
            const int n = BuiltinTypeAt(m_pos + 1, type);
            if (!n || type == "void") break;
            if (m_scoped && (type == "string" || type == "bool")) {   // natively OS2016 (design note 193)
                const KnownTy k = KnownType(e.get());
                const std::string from = k.wholeLit ? std::string("long") : k.opt.empty() && (IsWholeKind(k.kind) || IsFloatKind(k.kind))
                                                                         ? std::string(KindWord(k.kind)) : std::string();
                if (!from.empty())
                    throw ScriptError("error OS2016: cannot convert " + from + " to " + type + " with `as`", Peek().line,
                                      Peek().column);
            }
            m_pos += 1 + (std::size_t)n;
            if (type == "string_view") type = "string";   // a script's text is one type (`d as string_view` of a dynamic)
            e = std::make_unique<CastExpr>(type, std::move(e));
        }
        return e;
    }
    // `s[a..b]`, `s[a..]`, `s[..b]` on text (design note 223): bytes a..b, which stop the program off a character's start
    // or outside the text, as natively; m_pos is at the `..`. A slice of an array or a List is programs only.
    ExprPtr TextSliceOf(ExprPtr of, ExprPtr from, const Token& at) {
        m_pos += 2;
        ExprPtr to;
        if (!Check(Tok::RBracket)) to = ParseExpression();
        Expect(Tok::RBracket, "']'");
        auto* lo = dynamic_cast<const NumberExpr*>(from.get());
        auto* hi = dynamic_cast<const NumberExpr*>(to.get());
        if (lo && hi && lo->v > hi->v)   // natively a constant range is checked when it compiles
            throw ScriptError("error OS2023: the range " + std::to_string((long long)lo->v) + ".." +
                              std::to_string((long long)hi->v) + " runs backwards", at.line, at.column);
        const KnownTy k = KnownType(of.get());
        const auto* var = dynamic_cast<const VarExpr*>(of.get());
        int nameFlags = 0;
        const std::string shown = var ? var->n : std::string("x");
        if (k.owned || (var && !var->dotted && SeenLine(var->n, nullptr, &nameFlags) && (nameFlags & kOwnedText)))
            throw ScriptError("error OS2012: `[a..b]` needs an array, a slice or a string_view, found string (take "
                              "`" + shown + ".AsStr()[a..b]` or `" + shown + ".Slice(a, b)`)", at.line, at.column);
        const bool items = var && !var->dotted && ItemsOfVar(var->n).first != KAny;
        if (k.kind != KString && (k.kind != 0 || !k.cls.empty() || !k.opt.empty() || items))
            throw ScriptError("a slice `x[a..b]` of an array or a List is not in the script VM yet (programs only); a slice "
                              "of text is", at.line, at.column);
        auto call = std::make_unique<CallExpr>("__text_slice");
        call->line = at.line;
        call->args.push_back(std::move(of));
        call->args.push_back(std::move(from));
        if (to) call->args.push_back(std::move(to));
        call->argNames.assign(call->args.size(), std::string());
        return call;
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
                const Token at = Prev();
                if (m_scoped && IsRangeAhead()) {   // `s[..b]`
                    e = TextSliceOf(std::move(e), std::make_unique<NumberExpr>(0.0), at);
                    continue;
                }
                ExprPtr idx;
                {
                    const bool saved = m_rangeHead;
                    m_rangeHead = m_scoped;   // `s[a..b]`: the `..` after a is the slice's
                    idx = ParseExpression();
                    m_rangeHead = saved;
                }
                if (m_scoped && IsRangeAhead()) {
                    e = TextSliceOf(std::move(e), std::move(idx), at);
                    continue;
                }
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
            } else if (Check(Tok::Ident) && Peek().text == "catch" && Peek().line == Prev().line) {
                // `F(x) catch v` (design note 182, as natively): v when the call throws
                const Token cw = m_toks[m_pos++];
                const bool call = e->kind == ExprKind::Call || e->kind == ExprKind::MethodCall;
                if (!call)
                    throw ScriptError("error OS2089: `catch` goes after a call of a function that can fail: F(x) catch 0",
                                      cw.line, cw.column);
                if (Check(Tok::Return) || Check(Tok::Break) || Check(Tok::Continue))
                    throw ScriptError("parse error: `catch " + Peek().text + "` is not in script files yet: use `catch` with "
                                      "a value, or `try { .. } catch (E e) { .. }`", Peek().line, Peek().column);
                const Token valueAt = Peek();
                ExprPtr orElse = ParseUnary();
                if (const Callee c = CalleeOf(e.get()); c.known) {   // S-99, as natively
                    if (c.err.empty())
                        throw ScriptError("error OS2094: this call cannot fail (its function does not throw): remove `catch`",
                                          cw.line, cw.column);
                    if (c.isVoid)
                        throw ScriptError("error OS2090: `" + c.display + "` gives no value, so `catch` has none to give "
                                          "instead: put the call in `try { } catch (" + c.err + " e) { }`", valueAt.line, valueAt.column);
                    m_handledCalls.insert(InnerCall(e.get()));
                }
                return std::make_unique<CatchExpr>(std::move(e), std::move(orElse));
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
        CheckViewWalked(e.get());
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
            // what the file around it declared (design note 154): a pattern's renamed names (`Has(v) => $"{v}"` read
            // an unknown `v`), enums, generics, classes
            p.m_renames = m_renames;
            p.m_enums = m_enums;
            p.m_enumValues = m_enumValues;
            p.m_enumInfo = m_enumInfo;
            p.m_userClasses = m_userClasses;
            p.m_genericFns = m_genericFns;
            p.m_genericClasses = m_genericClasses;
            p.m_fnTypeParams = m_fnTypeParams;
            ExprPtr value = p.ParseExpression();
            // `{hp:.2f}`, `{name:>8}`: a format spec after the ':', as format() takes
            if (!piece.marks.empty() && m_scoped && detail::IsNativeMarks(piece.marks)) {
                // the native compiler's marks ($"{v:X8}", `+`, `0`, a width, `.N`): written as it writes them
                // (design note 220); other specs, as format() takes them
                auto call = std::make_unique<CallExpr>("__marks");
                call->line = Prev().line;
                call->args.push_back(std::move(value));
                call->args.push_back(std::make_unique<StringExpr>(piece.marks));
                call->argNames.assign(call->args.size(), std::string());
                value = std::move(call);
            } else if (!piece.marks.empty()) {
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
    struct RefArg { std::size_t arg; std::string name; std::string index; int line, column; bool literal = false; double literalValue = 0; };   // design notes 139, 146
    /// An argument whose type the reader knows, to check against the called function's parameter once every function
    /// is known (functions may come after their calls): a `T?` where the parameter wants its item (OS2002), and a
    /// `ref` argument whose number type is not exactly the parameter's (OS2002). Design note 146, as natively.
    /// Since design note 190 also any argument of known type (`F(2.5)` for a `long` parameter): `value` is it.
    struct ArgCheck { std::string fn; std::size_t arg; std::string optional; unsigned char kind; bool isRef; int line, column; KnownTy value; };
    std::vector<ArgCheck> m_argChecks;
    void NoteCallArguments(const std::string& fn, const CallExpr& call, const std::vector<RefArg>& refs,
                           const std::vector<Token>& starts) {
        if (!m_scoped || !m_fnNames.count(fn) || SeenLine(fn)) return;
        for (const std::string& n : call.argNames) if (!n.empty()) return;   // named arguments: not checked here
        if (auto sl = m_sliceParams.find(fn); sl != m_sliceParams.end())   // a constant array to a plain slice (note 210)
            for (std::size_t i = 0; i < call.args.size() && i < starts.size() && i < sl->second.size(); ++i) {
                const auto* v = dynamic_cast<const VarExpr*>(call.args[i].get());
                if (!sl->second[i].empty() && v && !v->dotted)
                    if (const NameInfo* ni = SeenInfo(v->n); ni && (ni->flags & kReadOnlySlice))
                        throw ScriptError("error OS2002: expected " + sl->second[i] + "[], found const " + sl->second[i] + "[]",
                                          starts[i].line, starts[i].column);
                if (!sl->second[i].empty() && v && !v->dotted && IsConstArray(v->n))
                    throw ScriptError("error OS2022: `" + v->n + "` is a constant array: it is lent only as a read-only slice, "
                                      "`const " + sl->second[i] + "[]` (a slice can change its items) (copy it into a "
                                      "variable to change the copy: `var t = " + v->n + "`)", starts[i].line, starts[i].column);
            }
        for (std::size_t i = 0; i < call.args.size() && i < starts.size(); ++i) {
            bool isRef = false;
            for (const RefArg& r : refs) isRef = isRef || r.arg == i;
            if (isRef) continue;
            const KnownTy v = KnownType(call.args[i].get());
            if (!v.opt.empty() || v.kind || v.wholeLit)
                m_argChecks.push_back({fn, i, v.opt, 0, false, starts[i].line, starts[i].column, v});
        }
        for (const RefArg& r : refs) {
            if (!r.index.empty()) continue;
            const NameInfo* ni = SeenInfo(r.name);
            if (ni && ni->optional.empty() && IsExactNumberKind(ni->kind))
                m_argChecks.push_back({fn, r.arg, std::string(), ni->kind, true, r.line, r.column, KnownTy()});
        }
    }
    void CheckCallArguments(const std::unordered_map<std::string, FunctionDecl>& funcs) const {
        for (const ArgCheck& c : m_argChecks) {
            auto f = funcs.find(c.fn);
            if (f == funcs.end() || c.arg >= f->second.params.size()) continue;
            const FunctionDecl& d = f->second;
            const unsigned char pk = c.arg < d.paramKinds.size() ? (unsigned char)(d.paramKinds[c.arg] & 0x0F) : (unsigned char)0;
            const unsigned char pi = c.arg < d.paramItems.size() ? d.paramItems[c.arg] : (unsigned char)0;
            if (!c.isRef && pk && !(pi & kOptionalItems) && !d.IsRefParam(c.arg))
                if (const std::string found = Mismatch(pk, c.value); !found.empty())
                    throw ScriptError(std::string("error OS2002: expected ") + KindWord(pk) + ", found " + found, c.line, c.column);
            if (c.isRef && d.IsRefParam(c.arg) && IsExactNumberKind(pk) && pk != c.kind)
                throw ScriptError(std::string("error OS2002: expected ") + KindWord(pk) + ", found " + KindWord(c.kind) +
                                  " (a `ref` argument has exactly the parameter's type)", c.line, c.column);
        }
    }
    void ParseCallArguments(std::vector<ExprPtr>& args, std::vector<std::string>& names, std::vector<RefArg>* refs = nullptr,
                            std::vector<Token>* starts = nullptr) {
        if (Check(Tok::RParen)) return;
        do {
            if (starts) starts->push_back(Peek());
            std::string nm;
            if (Check(Tok::Ident) && m_pos + 1 < m_toks.size() && m_toks[m_pos + 1].type == Tok::Colon) {
                nm = m_toks[m_pos].text;
                m_pos += 2;
            }
            names.push_back(std::move(nm));
            if (RefArgumentAhead()) {   // `F(ref x)` (design note 139)
                if (!refs)
                    throw ScriptError("error OS2048: `ref` lends a place to a function's `ref` parameter (`F(ref x)`); "
                                      "this call has none", Peek().line, Peek().column);
                args.push_back(ParseRefArgument(args.size(), *refs));
                continue;
            }
            args.push_back(ParseExpression());
        } while (Match(Tok::Comma));
    }
    // ---- `ref` arguments (design note 139). The VM passes `ref x` as a marked value (`__ref_mark`); the called
    // function gives back its `ref` parameters' last values with its result, and the call's code writes each into its
    // place (`__ref_result($r = F(..), x = __ref_out($r, 0, "F"))`): the caller's variable, field or list item ends with
    // what the function left in the parameter, as natively. A list item's index is worked out once.
    bool RefArgumentAhead() const {
        if (!Check(Tok::Ident) || Peek().text != "ref") return false;
        const Token& n = m_toks[m_pos + 1];
        return n.line == Peek().line && n.type != Tok::Comma && n.type != Tok::RParen && n.type != Tok::Colon &&
               n.type != Tok::Assign;
    }
    ExprPtr ParseRefArgument(std::size_t arg, std::vector<RefArg>& refs) {
        const Token& word = Peek();
        const int line = word.line;
        ++m_pos;
        const Token& at = Peek();
        ExprPtr place = ParseExpression();
        RefArg r{arg, "", "", at.line, at.column};
        if (auto* v = dynamic_cast<VarExpr*>(place.get())) {
            r.name = v->n;
        } else if (auto* ix = dynamic_cast<IndexExpr*>(place.get()); ix && dynamic_cast<VarExpr*>(ix->arr.get())) {
            r.name = static_cast<VarExpr*>(ix->arr.get())->n;
            r.index = HiddenName("$refindex");   // `ref xs[i]`: i worked out once, for the argument and the write
            Hoist(r.index, line);
            ix->index = std::make_unique<AssignExpr>(r.index, std::move(ix->index));
        } else {
            throw ScriptError("error OS2019: this cannot be assigned to (`ref` lends a variable, a field or a list item)",
                              at.line, at.column);
        }
        for (const RefArg& o : refs)
            if (r.index.empty() && o.index.empty() && o.name == r.name)
                throw ScriptError("error OS2049: `" + r.name + "` is lent to be changed twice in this call", at.line, at.column);
        if (!r.index.empty()) {   // design note 146: two items of one List variable, as natively
            auto* ix = static_cast<IndexExpr*>(place.get());
            const auto* given = static_cast<const AssignExpr*>(ix->index.get())->value.get();
            const auto* lit = dynamic_cast<const NumberExpr*>(given);
            for (const RefArg& o : refs) {
                if (o.index.empty() || o.name != r.name) continue;
                if (lit && o.literal && lit->v == o.literalValue)   // the same item, known while compiling: OS2049
                    throw ScriptError("error OS2049: `" + r.name + "` is lent to be changed twice in this call", at.line, at.column);
                auto check = std::make_unique<CallExpr>("__ref_index_check");   // else the native panic while running
                check->line = line;
                check->args.push_back(VarOf(o.index, line));
                check->args.push_back(std::move(ix->index));
                check->argNames.assign(2, "");
                ix->index = std::move(check);
            }
            r.literal = lit != nullptr;
            r.literalValue = lit ? lit->v : 0;
        }
        refs.push_back(r);
        return CallOf("__ref_mark", line, std::move(place));
    }
    /// The call `call` (to `fname`) with `ref` arguments: its value, after each place got its parameter's last value.
    ExprPtr WithRefWrites(ExprPtr call, const std::string& fname, const std::vector<RefArg>& refs, int line) {
        if (refs.empty()) return call;
        const std::string r = HiddenName("$ref");
        Hoist(r, line);
        auto res = std::make_unique<CallExpr>("__ref_result");
        res->line = line;
        res->args.push_back(std::make_unique<AssignExpr>(r, std::move(call)));
        for (const RefArg& a : refs) {
            auto out = std::make_unique<CallExpr>("__ref_out");
            out->line = line;
            out->args.push_back(VarOf(r, line));
            out->args.push_back(std::make_unique<NumberExpr>((double)a.arg));
            out->args.push_back(std::make_unique<StringExpr>(fname));
            ExprPtr write;
            if (a.index.empty()) write = std::make_unique<AssignExpr>(a.name, std::move(out));
            else write = std::make_unique<IndexAssignExpr>(VarOf(a.name, line), VarOf(a.index, line), std::move(out));
            write->line = line;
            res->args.push_back(std::move(write));
        }
        return res;
    }

    // ---- `T?` patterns and `match` (design note 138), as natively: lowered to the VM's own nodes, so the bytecode
    // format of the instructions is unchanged. A pattern's name becomes a hidden local (m_renames) seen only where
    // natively it is; a `match` keeps its value in a hidden local and is an `if` chain (a statement) or a `?:` chain
    // (a value). The checks the native compiler makes while compiling are made here while parsing, where the patterns
    // alone decide them (OS2050 coverage, OS2051 an arm never reached, OS2104 a name outside a condition).
    static bool IsCallOf(const Expr* e, const char* name) {
        auto* c = dynamic_cast<const CallExpr*>(e);
        return c && c->name == name;
    }
    static ExprPtr CallOf(const char* name, int line, ExprPtr arg = nullptr) {
        auto c = std::make_unique<CallExpr>(name);
        c->line = line;
        if (arg) c->args.push_back(std::move(arg));
        return c;
    }
    static ExprPtr VarOf(const std::string& n, int line) {
        auto v = std::make_unique<VarExpr>(n);
        v->line = line;
        return v;
    }
    static ExprPtr AndOf(ExprPtr a, ExprPtr b) {
        if (!a) return b;
        if (!b) return a;
        return std::make_unique<LogicalExpr>(Tok::And, std::move(a), std::move(b));
    }
    static ExprPtr IsOf(ExprPtr v, const char* type) {
        return std::make_unique<BinaryExpr>(Tok::Is, std::move(v), std::make_unique<StringExpr>(type));
    }
    /// __bound(name = value): true, after setting the hidden local `name`.
    static ExprPtr BindOf(const std::string& name, ExprPtr value, int line) {
        return CallOf("__bound", line, std::make_unique<AssignExpr>(name, std::move(value)));
    }
    std::string HiddenName(const std::string& base) { return base + "$" + std::to_string(m_hidden++); }
    /// `var name` before the statement being read (ParseStatement puts it there).
    void Hoist(const std::string& name, int line) {
        auto d = std::make_unique<VarDeclStmt>(name, nullptr);
        d->line = line;
        m_hoists.push_back(std::move(d));
    }
    /// A name a pattern gave: its hidden local while the pattern's scope is read.
    std::string Renamed(const std::string& name) const {
        if (m_renames.empty()) return name;
        const std::size_t dot = name.find('.');
        const std::string root = dot == std::string::npos ? name : name.substr(0, dot);
        for (auto it = m_renames.rbegin(); it != m_renames.rend(); ++it)
            if (it->first == root) return it->second + (dot == std::string::npos ? "" : name.substr(dot));
        return name;
    }
    /// The names `x is Has(v)` gave in the condition `cond` of an `if` or `while` (from m_binds[from]): each must be
    /// a test of the condition alone or joined with `&&`, as natively (OS2104).
    void TakeBinds(std::size_t from, const Expr* cond) {
        if (m_binds.size() <= from) return;
        std::set<const Expr*> tests;
        std::vector<const Expr*> todo{cond};
        while (!todo.empty()) {
            const Expr* e = todo.back();
            todo.pop_back();
            tests.insert(e);
            if (auto* l = dynamic_cast<const LogicalExpr*>(e); l && l->op == Tok::And) {
                todo.push_back(l->l.get());
                todo.push_back(l->r.get());
            }
        }
        for (std::size_t i = from; i < m_binds.size(); ++i)
            if (!tests.count(m_binds[i].node)) RefuseBind(m_binds[i]);
        m_binds.resize(from);
    }
    struct PendingBind { const Expr* node; int line, column; };
    [[noreturn]] static void RefuseBind(const PendingBind& b) {
        throw ScriptError("error OS2104: a pattern after `is` names a value only in the condition of `if` or `while` "
                          "(alone or joined with `&&`): write the test there, or use `_` instead of the name",
                          b.line, b.column);
    }

    struct Pat {
        enum class K { Any, Bind, Literal, Range, None, Has, Case } k = K::Any;
        std::string name;        ///< Bind: the name; Case: `Enum.Case`
        ExprPtr lo, hi;          ///< Literal: lo; Range: lo and hi
        bool inclusive = false;  ///< `..=`
        std::unique_ptr<Pat> sub;   ///< Has(sub)
        std::vector<std::unique_ptr<Pat>> subs;   ///< Case: `Rect(w, h)`'s patterns of its values (design note 154)
        bool data = false;       ///< Case: of an enum whose cases carry values
        std::string key;         ///< the pattern as written (an arm with the same one is never reached)
        int line = 0, column = 0;
    };
    /// One pattern: `_`, a name, a literal (`0`, `-1`, `'a'`, `"yes"`, `true`), a range (`0..10`, `'a'..='z'`), `None`,
    /// `Has(p)`, or an enum's case (`Red`, `Color.Red`). An enum case with values is refused: script files have no
    /// enums with values yet (S-96).
    std::unique_ptr<Pat> ParsePattern(bool inner = false) {
        auto p = std::make_unique<Pat>();
        const Token& at = Peek();
        p->line = at.line;
        p->column = at.column;
        const std::size_t from = m_pos;
        if (Check(Tok::Ident) && !(at.text == "true" || at.text == "false")) {
            const std::string w = m_toks[m_pos++].text;
            if (w == "_") p->k = Pat::K::Any;
            else if (w == "None" && !Check(Tok::LParen)) p->k = Pat::K::None;
            else if (w == "Has" && Check(Tok::LParen)) {
                if (inner) throw ScriptError("parse error: a `Has(..)` inside a pattern is not in script files yet", at.line, at.column);
                ++m_pos;
                p->k = Pat::K::Has;
                p->sub = ParsePattern(true);
                Expect(Tok::RParen, "')'");
            } else if (Check(Tok::LParen)) {   // `Rect(w, h)`: a case with values taken apart (design note 154)
                std::string q = w;
                if (!FindCase(q) && (w.find('.') != std::string::npos || !EnumCaseNamed(w, q)))
                    throw ScriptError("error OS2052: `" + w + "` is not a case of an enum of this file", at.line, at.column);
                const EnumCase* c = FindCase(q);
                if (!c->hasValues)
                    throw ScriptError("error OS2052: `" + q + "` carries no values: leave the ( ) out", at.line, at.column);
                ++m_pos;
                p->k = Pat::K::Case;
                p->name = q;
                p->data = true;
                p->lo = std::make_unique<NumberExpr>(c->value);
                if (!Check(Tok::RParen)) {
                    do { p->subs.push_back(ParsePattern(true)); } while (Match(Tok::Comma));
                }
                Expect(Tok::RParen, "')'");
                if (p->subs.size() != c->types.size())
                    throw ScriptError("error OS2052: `" + q + "` carries " + Carries(c->types.size()) + ", the pattern has " +
                                      std::to_string(p->subs.size()), at.line, at.column);
            } else if (auto it = m_enumValues.find(w); it != m_enumValues.end()) {
                p->k = Pat::K::Case;
                p->name = w;
                p->lo = std::make_unique<NumberExpr>(it->second);
            } else if (w.find('.') == std::string::npos && EnumCaseNamed(w, p->name)) {
                p->k = Pat::K::Case;
                p->lo = std::make_unique<NumberExpr>(m_enumValues[p->name]);
            } else if (w.find('.') != std::string::npos) {
                throw ScriptError("error OS2052: `" + w + "` is not a case of an enum of this file", at.line, at.column);
            } else {
                p->k = Pat::K::Bind;
                p->name = w;
            }
        } else {
            const bool saved = m_rangeHead;
            m_rangeHead = true;
            struct Restore { bool& b; bool v; ~Restore() { b = v; } } restore{m_rangeHead, saved};
            p->k = Pat::K::Literal;
            p->lo = ParseUnary();
            if (IsRangeAhead()) {
                m_pos += 2;
                p->k = Pat::K::Range;
                p->inclusive = Match(Tok::Assign);
                p->hi = ParseUnary();
            }
        }
        for (std::size_t i = from; i < m_pos; ++i) {   // the pattern as written: its tokens' kinds and texts
            p->key += std::to_string((int)m_toks[i].type) + ":" + m_toks[i].text + " ";
        }
        return p;
    }
    /// The bare case name `w` of an enum of this file (the first enum that has it): `qualified` is `Enum.w`.
    bool EnumCaseNamed(const std::string& w, std::string& qualified) const {
        for (const std::string& en : m_enums)
            if (m_enumValues.count(en + "." + w)) { qualified = en + "." + w; return true; }
        return false;
    }
    /// The test of pattern p against the value `subject()` gives (null: always true); its names become hidden locals
    /// (declared through `declare`, set in the test) and are renamed in `renames`.
    using Subject = std::function<ExprPtr()>;
    using Declare = std::function<void(const std::string&)>;
    ExprPtr PatternTest(const Pat& p, const Subject& subject, const Declare& declare, int line) {
        switch (p.k) {
            case Pat::K::Any: return nullptr;
            case Pat::K::Bind: {
                CheckNewName(p.name, p.line, p.column);   // a pattern's name hides none either (design note 144)
                const std::string h = HiddenName(p.name);
                if (m_inHas > 0 && !m_subjectInto.empty()) m_pointsInto[h] = m_subjectInto;   // the item of `Has(p)`
                declare(h);
                m_renames.push_back({p.name, h});
                return BindOf(h, subject(), line);
            }
            case Pat::K::Literal:
                return std::make_unique<BinaryExpr>(Tok::Eq, subject(), CloneLiteral(*p.lo));
            case Pat::K::Case: {
                const std::size_t dot = p.name.rfind('.');
                auto info = m_enumInfo.find(p.name.substr(0, dot));
                if (info == m_enumInfo.end() || !info->second.hasData)
                    return std::make_unique<BinaryExpr>(Tok::Eq, subject(), CloneLiteral(*p.lo));
                // a case of an enum with values: __enum_is(x, "E", "Case"), then each value's pattern (design note 154)
                auto is = CallOf("__enum_is", line, subject());
                static_cast<CallExpr&>(*is).args.push_back(std::make_unique<StringExpr>(p.name.substr(0, dot)));
                static_cast<CallExpr&>(*is).args.push_back(std::make_unique<StringExpr>(p.name.substr(dot + 1)));
                ExprPtr test = std::move(is);
                for (std::size_t i = 0; i < p.subs.size(); ++i) {
                    Subject item = [&, i]() {
                        auto get = CallOf("__enum_item", line, subject());
                        static_cast<CallExpr&>(*get).args.push_back(std::make_unique<NumberExpr>((double)i));
                        return get;
                    };
                    test = AndOf(std::move(test), PatternTest(*p.subs[i], item, declare, line));
                }
                return test;
            }
            case Pat::K::Range:
                return AndOf(std::make_unique<BinaryExpr>(Tok::Ge, subject(), CloneLiteral(*p.lo)),
                             std::make_unique<BinaryExpr>(p.inclusive ? Tok::Le : Tok::Lt, subject(), CloneLiteral(*p.hi)));
            case Pat::K::None: return IsOf(subject(), "None");
            case Pat::K::Has: {
                Subject item = [&]() { return CallOf("__item", line, subject()); };
                ++m_inHas;
                struct Out { int& n; ~Out() { --n; } } out{m_inHas};
                return AndOf(IsOf(subject(), "Has"), PatternTest(*p.sub, item, declare, line));
            }
        }
        return nullptr;
    }
    /// A literal pattern's value again (a number, text, a char, a bool, or `-` before a number).
    static ExprPtr CloneLiteral(const Expr& e) {
        if (auto* n = dynamic_cast<const NumberExpr*>(&e)) return std::make_unique<NumberExpr>(*n);
        if (auto* s = dynamic_cast<const StringExpr*>(&e)) return std::make_unique<StringExpr>(*s);
        if (auto* b = dynamic_cast<const BoolExpr*>(&e)) return std::make_unique<BoolExpr>(b->v);
        if (auto* u = dynamic_cast<const UnaryExpr*>(&e); u && u->op == Tok::Minus && u->e)
            return std::make_unique<UnaryExpr>(Tok::Minus, CloneLiteral(*u->e));
        throw ScriptError("error OS2052: a pattern's value is a literal (a number, a char, text or true/false)", e.line, 0);
    }
    static bool Irrefutable(const Pat& p) { return p.k == Pat::K::Any || p.k == Pat::K::Bind; }
    static bool AllIrrefutable(const std::vector<std::unique_ptr<Pat>>& subs) {
        for (const auto& s : subs) if (!Irrefutable(*s)) return false;
        return true;
    }

    /// `match (x) {` at m_pos: the word, then '(' .. ')' and '{' on the line of the ')'.
    bool MatchAhead() const {
        if (!Check(Tok::Ident) || Peek().text != "match" || m_toks[m_pos + 1].type != Tok::LParen) return false;
        int depth = 0;
        for (std::size_t i = m_pos + 1; m_toks[i].type != Tok::End; ++i) {
            if (m_toks[i].type == Tok::LParen) ++depth;
            else if (m_toks[i].type == Tok::RParen && --depth == 0)
                return m_toks[i + 1].type == Tok::LBrace && m_toks[i + 1].line == m_toks[i].line;
        }
        return false;
    }
    /// An arm that is not a `{ }` block ends at a line break, a ',' or a ';' (natively the same): a ';' is put where
    /// the next line starts, so `0 => "zero"` then `-1 => ..` on the next line is not read as "zero" - 1.
    void EndArmAtLineBreak() {
        if (Check(Tok::LBrace)) return;
        const int line = Peek().line;
        int depth = 0;
        for (std::size_t i = m_pos; m_toks[i].type != Tok::End; ++i) {
            const Tok t = m_toks[i].type;
            if (depth == 0 && i > m_pos && m_toks[i].line != line && m_toks[i - 1].line != m_toks[i].line) {
                if (t == Tok::RBrace || t == Tok::Comma || t == Tok::Semicolon) return;
                Token semi = m_toks[i];
                semi.type = Tok::Semicolon;
                semi.text.clear();
                m_toks.insert(m_toks.begin() + (std::ptrdiff_t)i, semi);
                return;
            }
            if (t == Tok::LParen || t == Tok::LBracket || t == Tok::LBrace) ++depth;
            else if (t == Tok::RParen || t == Tok::RBracket || t == Tok::RBrace) {
                if (depth == 0) return;   // the match's own '}'
                --depth;
            }
        }
    }
    struct Arm { std::unique_ptr<Pat> pat; bool guarded = false; StmtList body; ExprPtr value; };
    /// The arms of a `match` (m_pos after its '{'), to its '}'. `value`: each arm gives a value, else a statement.
    /// `declare` makes a hidden local for a pattern's name; each arm's test is in `tests` (null: always true).
    std::vector<Arm> ParseArms(const Token& at, bool value, const Subject& subject, const Declare& declare,
                               std::vector<ExprPtr>& tests) {
        std::vector<Arm> arms;
        bool all = false;
        std::set<std::string> literals, covered;   // literal arms; cases (and None, Has) an arm without `if` takes
        auto never = [](const Pat& p, const std::string& why) {
            throw ScriptError("error OS2051: this arm is never reached: " + why, p.line, p.column);
        };
        while (!Check(Tok::RBrace) && !Check(Tok::End)) {
            if (Match(Tok::Comma) || Match(Tok::Semicolon)) continue;
            Arm arm;
            arm.pat = ParsePattern();
            const Pat& p = *arm.pat;
            if (all) never(p, "an arm above already takes every value");
            if ((p.k == Pat::K::Literal || p.k == Pat::K::Range) && !literals.insert(p.key).second)
                never(p, "an arm above has the same value");
            const std::string caseKey = p.k == Pat::K::Case && AllIrrefutable(p.subs) ? p.name : p.k == Pat::K::None ? "None"
                                      : p.k == Pat::K::Has && Irrefutable(*p.sub) ? "Has" : "";
            if (!caseKey.empty() && covered.count(caseKey)) never(p, "an arm above already takes every " + caseKey);
            const std::size_t renamesAt = m_renames.size();
            ExprPtr test = PatternTest(p, subject, declare, p.line);
            ExprPtr guard;
            if (Check(Tok::If)) {
                ++m_pos;
                guard = ParseExpression();
                arm.guarded = true;
            }
            Expect(Tok::Arrow, "'=>' after the pattern");
            EndArmAtLineBreak();
            if (value) arm.value = ParseExpression();
            else arm.body = ParseBlockOrStmt();
            m_renames.resize(renamesAt);
            Match(Tok::Comma);
            Match(Tok::Semicolon);
            if (!arm.guarded) {
                if (Irrefutable(p)) all = true;
                if (!caseKey.empty()) covered.insert(caseKey);
            }
            tests.push_back(AndOf(std::move(test), std::move(guard)));
            arms.push_back(std::move(arm));
        }
        Expect(Tok::RBrace, "'}'");
        if (!all) {
            const std::string missing = Uncovered(arms);
            if (!missing.empty()) throw ScriptError("error OS2050: this `match` does not cover " + missing, at.line, at.column);
        }
        return arms;
    }
    /// What the arms (none of them taking every value) leave out, from their patterns alone: "" when they cover the
    /// value (true and false; None and Has(_); every case of an enum).
    std::string Uncovered(const std::vector<Arm>& arms) const {
        bool sawTrue = false, sawFalse = false, sawNone = false, sawHas = false, optional = false;
        std::set<std::string> cases;
        std::string en;
        for (const Arm& a : arms) {
            const bool guarded = a.guarded;
            const Pat& p = *a.pat;
            if (p.k == Pat::K::None || p.k == Pat::K::Has) optional = true;
            if (guarded) continue;
            if (p.k == Pat::K::None) sawNone = true;
            if (p.k == Pat::K::Has && Irrefutable(*p.sub)) sawHas = true;
            if (p.k == Pat::K::Literal)
                if (auto* b = dynamic_cast<const BoolExpr*>(p.lo.get())) (b->v ? sawTrue : sawFalse) = true;
            if (p.k == Pat::K::Case) {
                if (AllIrrefutable(p.subs)) cases.insert(p.name);
                if (en.empty()) en = p.name.substr(0, p.name.find('.'));
            }
        }
        if (optional) return sawNone && sawHas ? "" : sawNone ? "Has(..)" : "None";
        if (sawTrue || sawFalse) return sawTrue && sawFalse ? "" : sawTrue ? "false" : "true";
        if (!en.empty()) {
            std::string missing;
            std::vector<std::pair<double, std::string>> all;
            for (const auto& kv : m_enumValues)
                if (kv.first.rfind(en + ".", 0) == 0) all.push_back({kv.second, kv.first});
            std::sort(all.begin(), all.end());
            for (const auto& c : all)
                if (!cases.count(c.second)) missing += (missing.empty() ? "" : ", ") + c.second;
            return missing;
        }
        return "every other value (add `_ =>`)";
    }
    /// `match (x) { arms }` as a statement: `var $m = x`, then `if (test) { body } else if ..`; when no arm takes
    /// every value, a last `else` stops with an error (natively impossible: the arms cover the value's type).
    StmtPtr ParseMatchStatement() {
        const Token at = Peek();
        m_pos += 2;   // match (
        const Token subjectAt = Peek();
        auto subjectExpr = ParseExpression();
        CheckMatchSubject(subjectExpr.get(), subjectAt);
        struct KeepInto { std::string& s; std::string v; ~KeepInto() { s = v; } } keepInto{m_subjectInto, m_subjectInto};
        m_subjectInto = PointsInto(subjectExpr.get());
        Expect(Tok::RParen, "')'");
        Expect(Tok::LBrace, "'{'");
        auto out = std::make_unique<MultiStmt>();
        out->line = at.line;
        out->column = at.column;
        const std::string m = HiddenName("$match");
        auto decl = std::make_unique<VarDeclStmt>(m, std::move(subjectExpr));
        decl->line = at.line;
        out->list.push_back(std::move(decl));
        auto subject = [&]() { return VarOf(m, at.line); };
        auto declare = [&](const std::string& h) {
            auto d = std::make_unique<VarDeclStmt>(h, nullptr);
            d->line = at.line;
            out->list.push_back(std::move(d));
        };
        std::vector<ExprPtr> tests;
        std::vector<Arm> arms = ParseArms(at, false, subject, declare, tests);
        StmtList chain;
        if (arms.empty() || tests.back()) {
            auto none = std::make_unique<ExprStmt>(CallOf("__no_arm", at.line));
            none->line = at.line;
            chain.push_back(std::move(none));
        }
        for (std::size_t i = arms.size(); i-- > 0;) {
            const int line = arms[i].pat->line;
            if (!tests[i]) {   // takes every value: the arms below it are never reached (refused above)
                auto b = std::make_unique<BlockStmt>();
                b->line = line;
                b->body = std::move(arms[i].body);
                chain.clear();
                chain.push_back(std::move(b));
                continue;
            }
            auto st = std::make_unique<IfStmt>();
            st->line = line;
            st->cond = std::move(tests[i]);
            st->thenB = std::move(arms[i].body);
            st->elseB = std::move(chain);
            chain.clear();
            chain.push_back(std::move(st));
        }
        for (auto& s : chain) out->list.push_back(std::move(s));
        return out;
    }
    /// `match (x) { pattern => value .. }` as a value: `(__bound($m = x) && test) ? value : test ? value : ..`, its
    /// hidden locals declared before the statement it is in.
    ExprPtr ParseMatchValue() {
        const Token at = Peek();
        m_pos += 2;   // match (
        const Token subjectAt = Peek();
        auto subjectExpr = ParseExpression();
        CheckMatchSubject(subjectExpr.get(), subjectAt);
        struct KeepInto { std::string& s; std::string v; ~KeepInto() { s = v; } } keepInto{m_subjectInto, m_subjectInto};
        m_subjectInto = PointsInto(subjectExpr.get());
        Expect(Tok::RParen, "')'");
        Expect(Tok::LBrace, "'{'");
        const std::string m = HiddenName("$match");
        Hoist(m, at.line);
        auto subject = [&]() { return VarOf(m, at.line); };
        auto declare = [&](const std::string& h) { Hoist(h, at.line); };
        std::vector<ExprPtr> tests;
        std::vector<Arm> arms = ParseArms(at, true, subject, declare, tests);
        ExprPtr chain = CallOf("__no_arm", at.line);
        for (std::size_t i = arms.size(); i-- > 0;) {
            if (!tests[i]) { chain = std::move(arms[i].value); continue; }
            auto t = std::make_unique<TernaryExpr>(std::move(tests[i]), std::move(arms[i].value), std::move(chain));
            t->line = arms[i].pat->line;
            chain = std::move(t);
        }
        // the value is worked out first, where the `match` stands
        ExprPtr set = BindOf(m, std::move(subjectExpr), at.line);
        if (auto* t = dynamic_cast<TernaryExpr*>(chain.get())) t->cond = AndOf(std::move(set), std::move(t->cond));
        else chain = std::make_unique<TernaryExpr>(std::move(set), std::move(chain), CallOf("__no_arm", at.line));
        chain->line = at.line;
        return chain;
    }
    /// What a pattern's name taken out of a `T?` (`Has(p)`) points into, when T is a struct or class of the file (design
    /// note 192, as natively): the variable's name, or "a place" (a list item, a field); "" when the item is copied.
    std::string PointsInto(const Expr* subject) const {
        const KnownTy s = KnownType(subject);
        if (s.opt.size() < 11 || !m_userClasses.count(s.opt.substr(9, s.opt.size() - 10))) return std::string();
        auto* v = dynamic_cast<const VarExpr*>(subject);
        return v && !v->dotted ? v->n : std::string("a place");
    }
    std::unordered_map<std::string, std::vector<unsigned char>> m_ownParams;
    std::unordered_map<std::string, std::vector<std::string>> m_sliceParams;
    std::unordered_map<std::string, std::vector<unsigned char>> m_viewParams;   // function -> 1 for each slice parameter   // function -> each plain `T[]`'s T (note 210)   // function -> 1 for each `own` parameter
    /// A name a waiting `defer` uses, while the rest of its block is read (design note 192): moving it is OS2185.
    struct DeferUse { std::string name; int line; std::size_t body; };
    std::vector<DeferUse> m_deferUsed;
    std::vector<std::string> m_lastDeferUses;   // CheckDeferUses's names, for the caller of DeferStart
    std::vector<std::pair<std::size_t, std::size_t>> m_deferInside;   // a `defer`'s code being read: (body, blocks)
    /// `own` arguments of the call of `fn` (design note 192, as natively): a local name moved while a `defer` that uses
    /// it waits, or from inside a `defer`, is OS2185 at the argument.
    void CheckMoves(const std::string& fn, const CallExpr& call, const std::vector<Token>& starts) const {
        if (!m_scoped) return;
        auto own = m_ownParams.find(fn);
        if (own == m_ownParams.end() || SeenLine(fn)) return;
        for (std::size_t i = 0; i < call.args.size() && i < own->second.size() && i < starts.size(); ++i) {
            auto* v = dynamic_cast<const VarExpr*>(call.args[i].get());
            if (!own->second[i] || !v || v->dotted || !SeenLine(v->n)) continue;
            if (!m_deferInside.empty() && DeclaredBefore(v->n, m_deferInside.back()))
                throw ScriptError("error OS2185: a `defer` cannot move `" + v->n + "`: it runs when its block ends, and `" +
                                  v->n + "` would then be left without a value (pass it without moving)",
                                  starts[i].line, starts[i].column);
            for (const DeferUse& d : m_deferUsed)
                if (d.name == v->n && d.body == m_names.size())
                    throw ScriptError("error OS2185: `" + v->n + "` is used by the `defer` on line " + std::to_string(d.line) +
                                      ", which runs when its block ends: its value cannot move out before then",
                                      starts[i].line, starts[i].column);
        }
    }
    /// The names the `defer` just read uses wait with it until its block ends; the size of m_deferUsed before them.
    std::size_t NoteDeferUses(int line) {
        const std::size_t at = m_deferUsed.size();
        for (const std::string& n : m_lastDeferUses) m_deferUsed.push_back({n, line, m_names.size()});
        return at;
    }
    /// `name` is declared outside the code read since `at` (a body's index and its number of blocks then).
    bool DeclaredBefore(const std::string& name, std::pair<std::size_t, std::size_t> at) const {
        for (std::size_t b = m_names.size(); b-- > 0;) {
            const NameScopes& s = m_names[b];
            for (std::size_t k = s.blocks.size(); k-- > 0;)
                if (s.blocks[k].count(name)) return b < at.first || (b == at.first && k < at.second);
            if (!s.lambda) return false;
        }
        return false;
    }
    std::string m_subjectInto;   // PointsInto of the `match` or `is` subject being read
    int m_inHas = 0;             // PatternTest is inside `Has(..)` (for `x is Has(p)`: the whole test)
    std::unordered_map<std::string, std::string> m_pointsInto;   // a pattern's hidden local -> what it points into
    /// A `match` on a struct or class of the file (design note 192, as natively): OS2012 at the value.
    void CheckMatchSubject(const Expr* subject, const Token& at) const {
        const KnownTy s = KnownType(subject);
        if (!s.cls.empty() && s.opt.empty())
            throw ScriptError("error OS2012: `match` needs an enum, an integer, a char, a bool or a string_view, found " + s.cls,
                              at.line, at.column);
    }
    /// `x is Has(p)` (m_pos at the '('): `__bound($is = x) && $is is Has && <p's test of the item>`. A name in p is a
    /// hidden local, seen by the rest of the condition and what it guards (m_binds: only an `if` or `while` condition
    /// may have one, OS2104).
    ExprPtr IsHasPattern(ExprPtr subjectExpr, const Token& isTok) {
        ++m_pos;   // (
        auto sub = ParsePattern(true);
        Expect(Tok::RParen, "')'");
        if (sub->k == Pat::K::Any) return IsOf(std::move(subjectExpr), "Has");
        struct KeepInto { std::string& s; std::string v; ~KeepInto() { s = v; } } keepInto{m_subjectInto, m_subjectInto};
        m_subjectInto = PointsInto(subjectExpr.get());
        ++m_inHas;   // `x is Has(p)`: p is the item
        struct Out { int& n; ~Out() { --n; } } outHas{m_inHas};
        const std::string t = HiddenName("$is");
        Hoist(t, isTok.line);
        auto subject = [&]() { return CallOf("__item", isTok.line, VarOf(t, isTok.line)); };
        auto declare = [&](const std::string& h) { Hoist(h, isTok.line); };
        ExprPtr test = AndOf(BindOf(t, std::move(subjectExpr), isTok.line), IsOf(VarOf(t, isTok.line), "Has"));
        test = AndOf(std::move(test), PatternTest(*sub, subject, declare, isTok.line));
        test->line = isTok.line;
        if (sub->k == Pat::K::Bind) m_binds.push_back({test.get(), isTok.line, isTok.column});
        return test;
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
        if (Match(Tok::LParen)) {
            const Token open = Prev();
            ExprPtr e;
            {   // `(a..b).Convert(..)`: a range at the start of a query (design note 231)
                const bool saved = m_rangeHead;
                if (m_scoped) m_rangeHead = true;
                try {
                    e = ParseExpression();
                } catch (...) {
                    m_rangeHead = saved;
                    throw;
                }
                m_rangeHead = saved;
            }
            if (m_scoped && IsRangeAhead()) {
                const Token dots = Peek();
                m_pos += 2;
                auto hi = ParseExpression();
                Expect(Tok::RParen, "')'");
                if (!Check(Tok::Dot) || m_toks[m_pos + 1].type != Tok::Ident ||
                    !(QueryViewStep(m_toks[m_pos + 1].text) || QueryResultStep(m_toks[m_pos + 1].text)))
                    throw ScriptError("error OS2161: a range is walked, not kept: `for i in a..b`, `foreach (i in a..b)`, or "
                                      "the start of a query (`(a..b).Convert(..)`)", dots.line, dots.column);
                auto r = std::make_unique<CallExpr>("__query_range");
                r->line = open.line;
                r->args.push_back(std::move(e));
                r->args.push_back(std::move(hi));
                r->argNames.assign(2, std::string());
                return r;
            }
            if (m_scoped && Check(Tok::Comma)) {   // `(a, b)`: a tuple of up to 4 items, as natively (T-26, design note 217)
                auto t = std::make_unique<CallExpr>("__tuple");
                t->line = open.line;
                t->args.push_back(std::move(e));
                while (Match(Tok::Comma)) t->args.push_back(ParseExpression());
                if (t->args.size() > 4)
                    throw ScriptError("error OS2162: a tuple has at most 4 items: use a struct, whose fields have names",
                                      open.line, open.column);
                t->argNames.assign(t->args.size(), std::string());
                Expect(Tok::RParen, "')'");
                return t;
            }
            Expect(Tok::RParen, "')'");
            return e;
        }
        if (Check(Tok::LBrace)) return ParseBraceList();   // int[] a = { 1, 2, 3 };
        if (Match(Tok::LBracket)) { // array literal [a, b, c]
            auto arr = std::make_unique<ArrayExpr>();
            if (!Check(Tok::RBracket)) {
                do { arr->elems.push_back(ParseExpression()); } while (Match(Tok::Comma));
            }
            Expect(Tok::RBracket, "']'");
            return arr;
        }
        if (MatchAhead()) return ParseMatchValue();   // `match (x) { p => value }` (design note 138)
        if (Check(Tok::If)) {   // `if (c) a else b` as a value (design note 143, as natively): the `?:` node
            const Token at = Peek();
            ++m_pos;
            Expect(Tok::LParen, "'('");
            ExprPtr cond = ParseExpression();
            Expect(Tok::RParen, "')'");
            ExprPtr a = ParseExpression();
            if (!Match(Tok::Else))
                throw ScriptError("error OS2103: an `if` that gives a value needs `else` with the value for the other case: "
                                  "if (c) a else b", at.line, at.column);
            ExprPtr b = ParseExpression();
            auto t = std::make_unique<TernaryExpr>(std::move(cond), std::move(a), std::move(b));
            t->line = at.line;
            return t;
        }
        if (Check(Tok::Ident)) {
            const int nameLine = Peek().line, nameCol = Peek().column;
            std::string name = Renamed(m_toks[m_pos++].text);   // a pattern's name: its hidden local (note 138)
            // C#-style `new Vector3(...)`, `new List<int>()`, `new int[] { 1, 2 }`.
            if (name == "new") return ParseNew();
            if (name == "None" && !Check(Tok::LParen)) return CallOf("__none", nameLine);   // a `T?` with nothing
            if ((name == "os" || name == "arch") && !Check(Tok::LParen) && NameIsConst(name) < 0)   // design note 157
                return std::make_unique<StringExpr>(name == "os" ? HostOs() : HostArch());
            // `Optional<long>.None`, `Optional<long>.Has(x)`: the cases of okay.core's Optional<T>, as natively
            if (name == "Optional" && Check(Tok::Lt)) {
                const std::size_t after = SkipTypeSuffix(m_pos);
                if (after != m_pos && m_toks[after].type == Tok::Dot && m_toks[after + 1].type == Tok::Ident &&
                    (m_toks[after + 1].text == "None" || m_toks[after + 1].text == "Has")) {
                    CheckTypeWords(m_pos, after);
                    std::string word;
                    const int n = BuiltinTypeAt(m_pos + 1, word);
                    const bool one = n && m_pos + 1 + (std::size_t)n + 1 == after;   // Optional<long>: its kind is kept
                    const unsigned char kind = one ? (unsigned char)(TypeKind(word) & 0x0F) : (unsigned char)KAny;
                    const bool has = m_toks[after + 1].text == "Has";
                    m_pos = after + 2;
                    if (!has) return CallOf("__none", nameLine);
                    Expect(Tok::LParen, "'('");
                    ExprPtr item = ParseExpression();
                    Expect(Tok::RParen, "')'");
                    return TypedItemsInit(std::move(item), {(unsigned char)(kOptionalItems | kind), false});
                }
            }
            // `Deque<T>()`, `PriorityQueue<T>()`, `PriorityQueueBy<T>(before)`: the library's (StdlibModules.cpp, design
            // note 184), a call of the native okay.collections.<Name>
            if ((name == "Deque" || name == "PriorityQueue" || name == "PriorityQueueBy") && Check(Tok::Lt)) {
                const std::size_t after = SkipTypeSuffix(m_pos);
                if (after != m_pos && m_toks[after].type == Tok::LParen) {
                    CheckTypeWords(m_pos - 1, after);
                    m_pos = after + 1;
                    auto call = std::make_unique<CallExpr>("okay.collections." + name);
                    call->line = nameLine;
                    if (!Check(Tok::RParen)) {
                        do { call->args.push_back(ParseExpression()); } while (Match(Tok::Comma));
                    }
                    Expect(Tok::RParen, "')'");
                    return call;
                }
            }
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
            // `T()` in a generic function: the zero of the type T stands for (design note 153)
            if (IsFnTypeParam(m_toks[m_pos - 1]) && Check(Tok::LParen) && m_toks[m_pos + 1].type == Tok::RParen) {
                m_pos += 2;
                return TypeParamValue(nullptr, name, nameLine);
            }
            // `Max<long>(a, b)`: a generic function with its type arguments, passed by name to its hidden parameters;
            // `Box<long> { v = 5 }`, `Box<long>(5)`: a generic struct or class with them (design note 153)
            // `b.Echo<long>(x)`: a method with its own type parameters (`obj.Method` is one name token)
            const std::string fnKey = m_genericFns.count(name) ? name
                : name.find('.') != std::string::npos && m_genericFns.count(name.substr(name.rfind('.') + 1))
                    ? name.substr(name.rfind('.') + 1) : std::string();
            if (Check(Tok::Lt) && (!fnKey.empty() || m_genericClasses.count(name))) {
                const std::size_t after = SkipTypeSuffix(m_pos);
                const bool cls = m_genericClasses.count(name) != 0;
                const Tok next = m_toks[after].type;
                if (after != m_pos && m_toks[after - 1].type == Tok::Gt &&
                    (next == Tok::LParen || (cls && next == Tok::LBrace && m_toks[after].line == nameLine))) {
                    const auto& tps = cls ? m_genericClasses[name] : m_genericFns[fnKey];
                    std::vector<ExprPtr> targs = ParseTypeArgs(after);
                    CheckTypeArgCount(cls ? name : fnKey, tps, targs.size(), nameLine, nameCol);
                    if (cls) {
                        auto made = std::make_unique<NewExpr>(name);
                        made->line = nameLine;
                        if (Match(Tok::LBrace)) {
                            made->args.push_back(std::make_unique<NumberExpr>(0.0));
                            made->argNames.push_back("{");
                            ParseFieldValues(made->args, made->argNames, nullptr);
                        } else {
                            Expect(Tok::LParen, "'('");
                            ParseCallArguments(made->args, made->argNames);
                            Expect(Tok::RParen, "')'");
                        }
                        AddTypeArgs(made->args, made->argNames, std::move(targs), tps);
                        return made;
                    }
                    Expect(Tok::LParen, "'('");
                    auto call = std::make_unique<CallExpr>(name);
                    call->line = Peek().line;
                    std::vector<RefArg> refs;
                    ParseCallArguments(call->args, call->argNames, &refs);
                    Expect(Tok::RParen, "')'");
                    AddTypeArgs(call->args, call->argNames, std::move(targs), tps);
                    if (!refs.empty()) {
                        const int line = call->line;
                        return WithRefWrites(std::move(call), name, refs, line);
                    }
                    return call;
                }
            }
            // An enum's names (design note 154): `Shape.Circle(2)`, `Maybe<long>.Some(4)`, `Color.Count`, `Color.Cases()`,
            // `Color.FromValue(n)`, `Color.Green.Name()`
            {
                std::vector<std::string> enumTypeArgs;
                bool typed = false;
                if (m_enums.count(name) && Check(Tok::Lt)) {   // `Maybe<long>.Some(4)`: the type arguments, as text
                    const std::size_t after = SkipTypeSuffix(m_pos);
                    if (after != m_pos && m_toks[after].type == Tok::Dot && m_toks[after + 1].type == Tok::Ident) {
                        for (ExprPtr& t : ParseTypeArgs(after))
                            enumTypeArgs.push_back(t->kind == ExprKind::String ? static_cast<StringExpr&>(*t).v : std::string());
                        CheckTypeArgCount(name, m_enumInfo[name].typeParams, enumTypeArgs.size(), nameLine, nameCol);
                        name += "." + m_toks[m_pos + 1].text;
                        m_pos += 2;
                        typed = true;
                    }
                }
                if (ExprPtr e = EnumName(name, nameLine, nameCol, typed ? &enumTypeArgs : nullptr)) return e;
            }
            // `Box { v = 5 }` of a generic struct: natively OS2053 (a literal's type arguments are not worked out)
            if (m_genericClasses.count(name) && Peek().line == nameLine && Check(Tok::LBrace) && m_userClasses.count(name))
                throw ScriptError("error OS2053: write the type arguments: " + TypeParamList(name, m_genericClasses[name]) +
                                  " { .. }", nameLine, nameCol);
            // Generic call `GetComponent<Type>(args)` — pass the type name as the
            // first argument so builtins can dispatch on it. (Bounds-checked: the
            // token stream has a single End sentinel, so peeking +3 can run off.)
            // A type of two words or more (`MaxValue<unsigned char>()`, `sync.Atomic<unsigned long>(0)`) is passed
            // with one space between them, as the type is spelled everywhere else (design note 241).
            std::size_t typeEnd = m_pos + 1;
            while (typeEnd < m_toks.size() && m_toks[typeEnd].type == Tok::Ident && typeEnd - m_pos <= 3) ++typeEnd;
            if (Check(Tok::Lt) && typeEnd > m_pos + 1 && typeEnd + 1 < m_toks.size() &&
                m_toks[typeEnd].type == Tok::Gt && m_toks[typeEnd + 1].type == Tok::LParen &&
                (typeEnd == m_pos + 2 || (m_scoped && TypeKind(Spell(m_pos + 1, typeEnd)) != KAny))) {
                std::string typeName = Spell(m_pos + 1, typeEnd);
                m_pos = typeEnd + 2;   // consume  < Type > (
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
                // `int(3.9)`: natively a number type's call makes a zero and takes no value (design note 193); the
                // VM converted, so the same text meant two things
                if (m_scoped && !Check(Tok::RParen) && !SeenLine(name) && !m_fnNames.count(name) && IsExactNumberKind(TypeKind(name)))
                    throw ScriptError("error OS2005: `" + name + "()` makes a value that starts as zeros and takes no "
                                      "arguments", nameLine, nameCol);
                // `Iterate(start, step)`: the start of a query (design note 231), unless the program has its own
                if (m_scoped && name == "Iterate" && !SeenLine(name) && !m_fnNames.count(name)) name = "__query_iterate";
                auto call = std::make_unique<CallExpr>(name); call->line = Peek().line;
                std::vector<RefArg> refs;
                std::vector<Token> starts;
                const Token& firstArg = Peek();
                ParseCallArguments(call->args, call->argNames, &refs, &starts);
                Expect(Tok::RParen, "')'");
                if (name == "panic") {   // the message: any text (design note 211), as natively
                    if (call->args.size() != 1)
                        throw ScriptError("error OS2005: `panic` takes 1 argument, got " + std::to_string(call->args.size()),
                                          nameLine, nameCol);
                    if (m_scoped && !dynamic_cast<const StringExpr*>(call->args[0].get())) {
                        const KnownTy k = KnownType(call->args[0].get());
                        const std::string found = !k.opt.empty() ? k.opt : !k.en.empty() ? k.en : !k.cls.empty() ? k.cls
                                                  : k.wholeLit ? "int" : k.floatLit ? "double"
                                                  : k.kind && k.kind != KString && k.kind != KAny ? KindWord(k.kind) : "";
                        if (!found.empty())
                            throw ScriptError("error OS2002: expected string_view, found " + found, firstArg.line, firstArg.column);
                    }
                }
                NoteCallArguments(name, *call, refs, starts);
                NoteFailingCall(call.get(), nameLine, nameCol);
                LendToSlices(call.get(), call->args, &call->argNames);
                CheckMoves(name, *call, starts);   // `own` arguments and `defer` (design note 192)   // checked against the function once it is known (note 146)
                if (m_scoped) CheckAtomicOrder(name, *call, starts);   // okay.sync (design note 239)
                if (m_scoped) CheckCollectionCall(name, *call, starts, nameLine, nameCol);   // design note 241
                NoteLiteralCall(name, *call, starts);   // design note 241
                if (const std::size_t dot = name.find('.'); m_scoped && dot != std::string::npos && call->args.size() == 1 &&
                    name.find('.', dot + 1) == std::string::npos && (name.compare(dot + 1, std::string::npos, "Add") == 0 ||
                                                                     name.compare(dot + 1, std::string::npos, "Push") == 0)) {
                    const auto items = ItemsOfVar(name.substr(0, dot));   // `xs.Add(a)` with a `T?` (design note 146)
                    if (!items.second && !(items.first & (kOptionalItems | kOptionalListItems)) && IsExactNumberKind(items.first))
                        CheckNotOptional(items.first, call->args[0].get());
                }
                if (!refs.empty()) {
                    const int line = call->line;
                    return WithRefWrites(std::move(call), name, refs, line);
                }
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
            if (auto it = m_enumValues.find(name); it != m_enumValues.end()) {   // State.Run: __enum("State", "Run", 1)
                auto e = std::make_unique<CallExpr>("__enum");   // prints its name in the typed model (design note 142)
                e->line = nameLine;
                const std::size_t dot = name.rfind('.');
                e->args.push_back(std::make_unique<StringExpr>(name.substr(0, dot)));
                e->args.push_back(std::make_unique<StringExpr>(name.substr(dot + 1)));
                e->args.push_back(std::make_unique<NumberExpr>(it->second));
                return e;
            }
            NoteRead(name, nameLine, nameCol);   // a name of a block that has ended (design note 144)
            auto var = std::make_unique<VarExpr>(name);
            var->line = nameLine;
            var->column = nameCol;
            return var;
        }
        throw ScriptError("parse error: unexpected " + GotText(), Peek().line, Peek().column);
    }

    // ---- Names and their scopes (design note 144, as natively: `Check.cpp` CheckNewName, Lookup, OuterVar,
    // ThisField). With the typed number model on (`okayscript script`, `okayscript --compile`) a block is a scope:
    // a name it declares is gone after it (OS2001 where it is read later), and a new name may not hide one the code
    // already sees (OS2004): a local of an enclosing block of the same function, a parameter, a top-level `const`
    // (from a function), a variable of the code around a lambda, a field (in a method). A name in a block that has
    // ended may be declared again. A function does not see the top level's variables, so it may reuse their names.
    // Under the engine's rules nothing is checked (its game scripts keep their old behaviour).
    /// What a declaration said of a name: its line, NameFlag bits, its exact type (a VarKind, 0 when not known) and,
    /// for a `T?`, "Optional<T>" (design note 146: a `T?` used as its item is refused while reading, as natively).
    /// `cls`: the class or struct of this file the name holds (`P p`, `var p = P(1)`), so `p.x` and `p.M()` have the
    /// field's and the method's declared types (design note 190).
    struct NameInfo { int line = 0; int flags = 0; unsigned char kind = 0; std::string optional; std::string cls;
                      KnownTy item; std::string en; };   // item: a `List<T>`'s T, a `Map<K, V>`'s V (design note 192)
    struct NameScopes {   // one function's, method's, lambda's or the top level's
        std::vector<std::unordered_map<std::string, NameInfo>> blocks{1};
        std::unordered_map<std::string, int> left;   // names of blocks already ended
        bool lambda = false;   // sees the names of the code around it
    };
    struct ClassDecl { std::string name; int line, column; bool param; };
    /// What a `defer` may not use (design note 146, as natively): a local `string_view` and a local holding a lambda
    /// (OS2186), and a `ref string_view` parameter it uses may not be set again before it runs (OS2185).
    enum NameFlag { kViewLocal = 1, kLambdaLocal = 2, kRefViewParam = 4, kReadOnlySlice = 8, kOwnedText = 16,
                    kDynamicName = 32, kListName = 64, kMapName = 128 };   // 32..128: design note 241   // 8: design note 210; 16: a `string` (note 225)
    bool m_scoped = false;                   // the typed number model was on when the parser was made
    bool m_importedModule = false;           // a file `import "file.okay"` loads: its variables are its functions' too
    bool m_moduleFile = false;               // a `module name` file in `okayscript script` (design note 242)
    /// A declaration starts here (what a module file's top level may hold, design note 242): a function, a type, an
    /// event, an import, a constant or a variable, with their modifiers and attributes.
    Token m_firstTopStatement{Tok::End, "", 0, 0};   // a program file's first top-level statement (design note 242)
    /// A function, a type, an import or a constant starts here: what a program file may hold beside `function main()`.
    bool TypeOrFunctionAhead() const {
        const Token& t = Peek();
        if (t.type == Tok::Function || t.type == Tok::Semicolon || t.type == Tok::At) return true;
        static const std::set<std::string> kWords = {"class", "struct", "enum", "interface", "import", "const", "type",
            "async", "export", "extern", "extend", "test", "when"};
        if (t.type != Tok::Ident) return false;
        if (kWords.count(t.text)) return true;
        // `public function`, `public class`: a modifier before one of them
        static const std::set<std::string> kMods = {"public", "private", "internal", "static", "unsafe", "shareable"};
        std::size_t i = m_pos;
        while (m_toks[i].type == Tok::Ident && kMods.count(m_toks[i].text)) ++i;
        return i != m_pos && (m_toks[i].type == Tok::Function || (m_toks[i].type == Tok::Ident && kWords.count(m_toks[i].text)));
    }
    bool DeclarationAhead() const {
        const Token& t = Peek();
        if (t.type == Tok::Function || t.type == Tok::Var || t.type == Tok::Semicolon || t.type == Tok::At) return true;
        static const std::set<std::string> kWords = {"class", "struct", "enum", "interface", "event", "import", "const",
            "type", "public", "private", "internal", "async", "static", "export", "extern", "unsafe", "shareable",
            "threadlocal", "extend", "test", "when"};
        if (t.type == Tok::Ident && kWords.count(t.text)) return true;
        if (t.type == Tok::Ident && m_toks[m_pos + 1].type == Tok::LBracket) {   // `int[SIZE] primes = ..` (design note 154)
            std::size_t j = m_pos + 2;
            while (m_toks[j].type != Tok::End && m_toks[j].type != Tok::RBracket && m_toks[j].line == t.line) ++j;
            if (m_toks[j].type == Tok::RBracket && m_toks[j + 1].type == Tok::Ident) return true;
        }
        return IsTypedVarDeclAhead();
    }
    std::vector<NameScopes> m_names{1};      // [0] the top level; innermost body last
    std::unordered_map<std::string, int> m_topConsts;   // the top level's `const`s: seen from functions too
    std::set<std::string> m_fnNames;         // every `function Name` of the file (a name read after a block)
    std::vector<ClassDecl>* m_classDecls = nullptr;   // the names a class's methods declare, checked against its fields
    bool m_nextBodyLambda = false;           // the next ParseParamsAndBody reads a local function's body
    std::string m_nextFnName;                // the name of the function the next ParseParamsAndBody reads (note 197)
    static bool IsHiddenName(const std::string& n) {
        return n.empty() || n == "_" || n[0] == '$' || n.compare(0, 2, "__") == 0 || n.find('$') != std::string::npos;
    }
    /// The line `name` was declared on in a scope the code being read sees, or 0; `top` is set when it is a top-level
    /// `const` seen from a function.
    int SeenLine(const std::string& name, bool* top = nullptr, int* flags = nullptr) const {
        for (std::size_t b = m_names.size(); b-- > 0;) {
            const NameScopes& s = m_names[b];
            for (auto it = s.blocks.rbegin(); it != s.blocks.rend(); ++it) {
                auto f = it->find(name);
                if (f != it->end()) { if (flags) *flags = f->second.flags; return f->second.line; }
            }
            if (s.lambda) continue;
            if (b > 0) {
                auto c = m_topConsts.find(name);
                if (c != m_topConsts.end()) { if (top) *top = true; return c->second; }
            }
            return 0;
        }
        return 0;
    }
    /// A new name (a variable, a loop's or `catch`'s name, a pattern's): OS2004 when it would hide one already seen.
    void CheckNewName(const std::string& name, int line, int column, bool param = false) {
        if (!m_scoped || IsHiddenName(name) || name.find('.') != std::string::npos) return;
        bool top = false;
        if (const int prev = SeenLine(name, &top)) {
            if (param && top)
                throw ScriptError("error OS2004: `" + name + "` is already defined at the top of the module", line, column);
            throw ScriptError("error OS2004: `" + name + "` is already defined (line " + std::to_string(prev) + ")", line, column);
        }
        if (m_classDecls) m_classDecls->push_back({name, line, column, param});
    }
    void AddName(const std::string& name, int line, bool isConst = false, int flags = 0, unsigned char kind = 0,
                 const std::string& optional = std::string(), const std::string& cls = std::string()) {
        if (!m_scoped || IsHiddenName(name) || name.find('.') != std::string::npos) return;
        m_names.back().blocks.back()[name] = NameInfo{line, flags, (unsigned char)(kind & 0x0F), optional, cls, KnownTy(), std::string()};
        if (isConst && m_names.size() == 1 && m_names.back().blocks.size() == 1) m_topConsts[name] = line;
    }
    void DeclareName(const std::string& name, int line, int column, bool param = false, int flags = 0,
                     unsigned char kind = 0, const std::string& optional = std::string(),
                     const std::string& cls = std::string()) {
        CheckNewName(name, line, column, param);
        AddName(name, line, false, flags, kind, optional, cls);
    }
    /// The declaration of a name the code being read sees (null: none, or not the typed model).
    const NameInfo* SeenInfo(const std::string& name) const {
        if (!m_scoped) return nullptr;
        for (std::size_t b = m_names.size(); b-- > 0;) {
            const NameScopes& sc = m_names[b];
            for (auto it = sc.blocks.rbegin(); it != sc.blocks.rend(); ++it) {
                auto f = it->find(name);
                if (f != it->end()) return &f->second;
            }
            if (!sc.lambda) return nullptr;
        }
        return nullptr;
    }
    // ---- What the reader knows of a value's type (design notes 146, 190): a name's declaration (and a `var`'s value),
    // a literal, a call of the file's function or method with a declared result, a field of a class or struct of the
    // file, `as`, and what the native operators make of known sides. Anything else is not known (0): it is checked
    // while running, as before. The one checker's first steps (design note 190): the same answers as `Check.cpp`
    // for these values, so a mistake the native compiler refuses is refused here before the script runs.
    std::unordered_map<std::string, std::unordered_map<std::string, KnownTy>> m_fieldTypes;    // class -> field
    std::unordered_map<std::string, std::unordered_map<std::string, KnownTy>> m_resultTypes;   // "" or class -> function
    // ---- typed errors in `okayscript script` (S-99; design note 212), with the native checker's rules and words: a call of
    // the file's function that throws is marked `try` or `catch` (OS2090), only such a call is (OS2094), and its error
    // goes to a `try` block that catches it or out of a function that says `throws` it (OS2091, OS2092)
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> m_throwTypes;   // owner -> function -> E
    std::unordered_map<std::string, std::set<std::string>> m_fileFns, m_voidFns;   // owner -> the file's functions
    std::unordered_map<std::string, std::set<std::string>> m_enumFrom;   // W -> each E a case `Case(from E e)` takes
    std::unordered_map<std::string, std::map<std::string, std::string>> m_fromCase;   // W -> E -> that case's name
    struct ErrCtx { std::string display, throws; bool lambda = false; };
    std::vector<ErrCtx> m_errCtx;                      // the function bodies being read, innermost last (none: the top level)
    std::vector<std::vector<std::string>> m_tryBlocks; // each `try` block's catch types around ("*": any)
    std::string m_topError;                            // the type of the first error that leaves the top-level code
    struct PendingCall { const Expr* e; int line, column; std::string display, name, err; };
    std::vector<PendingCall> m_pendingCalls;           // calls that can fail, checked at their statement's end
    std::set<const Expr*> m_handledCalls;              // those written with `try` or `catch`
    struct Callee { bool known = false, isVoid = false; std::string name, display, err; };
    /// The file's function or method a call runs, when the reader knows it (not a variable's function value, not the
    /// library's): its error type ("" none) and whether it gives no value.
    /// The slice parameters of the file's function or method a call runs (CalleeOf's resolution), or null.
    const std::vector<unsigned char>* ViewParamsOf(const Expr* e) const {
        const Callee c = CalleeOf(e);
        if (!c.known) return nullptr;
        std::string owner = c.display.size() > c.name.size() ? c.display.substr(0, c.display.size() - c.name.size() - 1) : std::string();
        for (int hops = 0; hops < 16; ++hops) {
            auto f = m_viewParams.find(owner.empty() ? c.name : owner + "." + c.name);
            if (f != m_viewParams.end()) return &f->second;
            if (owner.empty()) return nullptr;
            auto b = m_classBase.find(owner);
            if (b == m_classBase.end()) return nullptr;
            owner = b->second;
        }
        return nullptr;
    }
    /// An array given to a slice parameter is lent, not copied where it is kept (design note 212): __lend(arg).
    void LendToSlices(const Expr* call, std::vector<ExprPtr>& args, const std::vector<std::string>* names) {
        if (!m_scoped) return;
        const std::vector<unsigned char>* vp = ViewParamsOf(call);
        // okay.random's Rng.Shuffle(items) and ShuffleI32(items) change a slice's items: a fixed array given there is
        // lent too, as natively (design note 229)
        static const std::vector<unsigned char> kFirstLent{1};
        if (!vp && call && call->kind == ExprKind::Call) {
            const std::string& n = static_cast<const CallExpr*>(call)->name;
            const std::size_t dot = n.rfind('.');
            if (dot != std::string::npos && (n.compare(dot + 1, std::string::npos, "Shuffle") == 0 ||
                                             n.compare(dot + 1, std::string::npos, "ShuffleI32") == 0))
                vp = &kFirstLent;
        }
        if (!vp) return;
        for (std::size_t i = 0; i < args.size() && i < vp->size(); ++i) {
            if (!(*vp)[i] || (names && (names->size() <= i || !(*names)[i].empty()))) continue;
            auto lend = std::make_unique<CallExpr>("__lend");
            lend->line = args[i]->line;
            lend->args.push_back(std::move(args[i]));
            args[i] = std::move(lend);
        }
    }
    /// The call itself inside the value a call with `ref` arguments gives (`__ref_result($ref = F(..), ..)`).
    static const Expr* InnerCall(const Expr* e) {
        if (e && e->kind == ExprKind::Call && static_cast<const CallExpr*>(e)->name == "__ref_result") {
            auto* c = static_cast<const CallExpr*>(e);
            if (!c->args.empty() && c->args[0] && c->args[0]->kind == ExprKind::Assign)
                return static_cast<const AssignExpr*>(c->args[0].get())->value.get();
        }
        return e;
    }
    Callee CalleeOf(const Expr* e) const {
        Callee c;
        e = InnerCall(e);
        if (!m_scoped || !e) return c;
        std::string owner, name;
        if (e->kind == ExprKind::Call) {
            const std::string& n = static_cast<const CallExpr*>(e)->name;
            if (n.compare(0, 2, "__") == 0) return c;
            const std::size_t dot = n.rfind('.');
            if (dot == std::string::npos) {
                if (SeenLine(n)) return c;
                name = n;
            } else {
                const KnownTy o = DottedType(n.substr(0, dot));
                if (!o.opt.empty() || o.cls.empty()) return c;
                owner = o.cls;
                name = n.substr(dot + 1);
            }
        } else if (e->kind == ExprKind::MethodCall) {
            auto* m = static_cast<const MethodCallExpr*>(e);
            const KnownTy o = KnownType(m->obj.get());
            if (!o.opt.empty() || o.cls.empty()) return c;
            owner = o.cls;
            name = m->name;
        } else {
            return c;
        }
        for (int hops = 0; hops < 16; ++hops) {
            auto f = m_fileFns.find(owner);
            if (f != m_fileFns.end() && f->second.count(name)) {
                c.known = true;
                c.name = name;
                c.display = owner.empty() ? name : owner + "." + name;
                auto t = m_throwTypes.find(owner);
                if (t != m_throwTypes.end()) { auto e2 = t->second.find(name); if (e2 != t->second.end()) c.err = e2->second; }
                auto v = m_voidFns.find(owner);
                c.isVoid = v != m_voidFns.end() && v->second.count(name);
                return c;
            }
            if (owner.empty()) {   // okay.dynamic's ParseJson throws JsonError, as natively (design note 236)
                if (name == "ParseJson" && m_enumInfo.count("JsonError")) {
                    c.known = true;
                    c.name = c.display = name;
                    c.err = "JsonError";
                }
                return c;
            }
            auto b = m_classBase.find(owner);
            if (b == m_classBase.end()) return c;
            owner = b->second;
        }
        return c;
    }
    bool FromCase(const std::string& want, const std::string& err) const {
        auto f = m_enumFrom.find(want);
        return f != m_enumFrom.end() && f->second.count(err);
    }
    /// An error of type `err` from `what` goes to the innermost `try` block, or out of the function (native PassError).
    /// The enum it becomes on the way, when that is a `Case(from err e)` of another (design note 234); else "".
    std::string PassError(const std::string& err, int line, int column, const std::string& what) {
        if (!m_tryBlocks.empty()) {
            const std::vector<std::string>& types = m_tryBlocks.back();
            std::string list;
            for (const std::string& t : types) if (t == "*" || t == err) return std::string();
            for (const std::string& t : types) {
                if (FromCase(t, err)) return t;
                list += (list.empty() ? "" : ", ") + t;
            }
            throw ScriptError("error OS2092: " + what + " gives an error " + err + ", but this `try` block catches " + list +
                              ": an error changes type only where the code says how (`try { .. } catch (" + err +
                              " e) { throw .. }`, or a case of " + types[0] + " written `Case(from " + err + " e)`)", line, column);
        }
        if (m_errCtx.empty()) {   // the top level takes the type of the first error that leaves it
            if (m_topError.empty()) { m_topError = err; return std::string(); }
            if (m_topError == err) return std::string();
            if (FromCase(m_topError, err)) return m_topError;
            throw ScriptError("error OS2092: " + what + " gives an error " + err + ", but the top-level code throws " +
                              m_topError + ": an error changes type only where the code says how (`try { .. } catch (" + err +
                              " e) { throw .. }`, or a case of " + m_topError + " written `Case(from " + err + " e)`)", line, column);
        }
        const ErrCtx& f = m_errCtx.back();
        if (f.throws.empty()) {
            const std::string fix = f.lambda ? "this lambda does not throw (it throws only where a function type `(..) => R throws " +
                                                   err + "` is wanted): handle it here with `catch` or a `try` block"
                                             : "write `throws " + err + "` after the parameters of `" + f.display +
                                                   "`, or handle it with `catch`";
            throw ScriptError("error OS2091: " + what + " gives an error " + err + ", but nothing here takes it: " + fix, line, column);
        }
        if (f.throws != err && !FromCase(f.throws, err))
            throw ScriptError("error OS2092: " + what + " gives an error " + err + ", but `" + f.display + "` throws " + f.throws +
                              ": an error changes type only where the code says how (`try { .. } catch (" + err +
                              " e) { throw .. }`, or a case of " + f.throws + " written `Case(from " + err + " e)`)", line, column);
        return f.throws != err ? f.throws : std::string();
    }
    /// A call just read: one that can fail waits for its statement's end, where it must have been marked (OS2090).
    void NoteFailingCall(const Expr* e, int line, int column) {
        const Callee c = CalleeOf(e);
        if (c.known && !c.err.empty()) m_pendingCalls.push_back({e, line, column, c.display, c.name, c.err});
    }
    void CheckFailingCalls(std::size_t from) {
        for (std::size_t i = from; i < m_pendingCalls.size(); ++i) {
            const PendingCall& p = m_pendingCalls[i];
            if (m_handledCalls.count(p.e)) continue;
            throw ScriptError("error OS2090: `" + p.display + "` can fail with " + p.err + ", and the error cannot be ignored: "
                              "write `try " + p.name + "(..)` to pass it on, or `" + p.name + "(..) catch value` to use a "
                              "value instead", p.line, p.column);
        }
        if (m_pendingCalls.size() > from) m_pendingCalls.resize(from);
    }
    /// The catch types of the `try` block whose `{` is at `at` ("*" for `catch (e)` or a type that is no enum of the
    /// file), read ahead so the block's calls are checked against them; empty when it has no `catch`.
    std::vector<std::string> CatchTypesAhead(std::size_t at) const {
        std::vector<std::string> out;
        std::size_t q = at;
        auto skipBlock = [&](std::size_t from) {
            int d = 0;
            for (std::size_t k = from; m_toks[k].type != Tok::End; ++k) {
                if (m_toks[k].type == Tok::LBrace) ++d;
                else if (m_toks[k].type == Tok::RBrace && --d == 0) return k + 1;
            }
            return from;
        };
        q = skipBlock(q);
        while (m_toks[q].type == Tok::Ident && m_toks[q].text == "catch") {
            if (m_toks[q + 1].type != Tok::LParen) { out.push_back("*"); q = skipBlock(q + 1); continue; }
            std::size_t w = q + 2;
            if (m_toks[w].type == Tok::Var) ++w;
            if (m_toks[w].type == Tok::Ident && m_toks[w + 1].type == Tok::Ident && m_enums.count(m_toks[w].text))
                out.push_back(m_toks[w].text);
            else
                out.push_back("*");
            while (m_toks[w].type != Tok::RParen && m_toks[w].type != Tok::End) ++w;
            q = skipBlock(w + 1);
        }
        return out;
    }
    std::unordered_map<std::string, std::string> m_classBase;   // class -> the class it extends
    std::vector<std::string> m_classNames;   // the classes being read, innermost last (what `this` is)
    template <class Map> const KnownTy* MemberOf(const Map& m, std::string cls, const std::string& name) const {
        for (int hops = 0; !cls.empty() && hops < 16; ++hops) {
            auto c = m.find(cls);
            if (c != m.end()) {
                auto f = c->second.find(name);
                if (f != c->second.end()) return &f->second;
            }
            auto b = m_classBase.find(cls);
            if (b == m_classBase.end()) break;
            cls = b->second;
        }
        return nullptr;
    }
    /// The type of `a.b.c` (a dotted name): the first part a name of known class (or `this`), then its fields.
    KnownTy DottedType(const std::string& path) const {
        const std::size_t dot = path.find('.');
        const std::string first = path.substr(0, dot);
        std::string cls;
        if (first == "this") cls = m_classNames.empty() ? std::string() : m_classNames.back();
        else if (const NameInfo* n = SeenInfo(first); n && n->optional.empty()) cls = n->cls;
        KnownTy t;
        if (cls.empty()) return t;
        if (dot == std::string::npos) { t.cls = cls; return t; }   // the name itself (a call's receiver)
        for (std::size_t a = dot + 1; a <= path.size();) {
            std::size_t b = path.find('.', a);
            if (b == std::string::npos) b = path.size();
            const KnownTy* f = MemberOf(m_fieldTypes, cls, path.substr(a, b - a));
            if (!f) return KnownTy();
            t = *f;
            cls = t.cls;
            a = b + 1;
            if (b < path.size() && cls.empty()) return KnownTy();
        }
        return t;
    }
    /// What two known sides of an arithmetic operator make, as natively (Check.cpp Unify): a literal takes the other
    /// side's type, signed or unsigned whole numbers of one sign the wider, float and double a double. 0 otherwise.
    static KnownTy Combined(const KnownTy& a, const KnownTy& b) {
        KnownTy t;
        if (!a.opt.empty() || !b.opt.empty()) return t;
        if (a.wholeLit) return b;   // a literal takes the other side's type (a float literal: a double literal)
        if (b.wholeLit) return a;
        if (a.floatLit && b.floatLit) return a;
        if (a.floatLit && IsFloatKind(b.kind)) { t.kind = b.kind; return t; }   // `small * 2.0` stays a float
        if (b.floatLit && IsFloatKind(a.kind)) { t.kind = a.kind; return t; }
        if (a.kind == b.kind) { t.kind = a.kind; return t; }
        if (IsFloatKind(a.kind) && IsFloatKind(b.kind)) { t.kind = KF64; return t; }
        if (IsWholeKind(a.kind) && IsWholeKind(b.kind) && a.kind != KChar && b.kind != KChar &&
            IsUnsignedKind(a.kind) == IsUnsignedKind(b.kind))
            t.kind = KindSize(a.kind) >= KindSize(b.kind) ? a.kind : b.kind;
        return t;
    }
    static int KindSize(unsigned char k) {
        switch (k) {
            case KI8: case KU8: return 1; case KI16: case KU16: return 2; case KI32: case KU32: case KChar: case KF32: return 4;
            case KI64: case KU64: case KF64: return 8; default: return 0;
        }
    }
    KnownTy KnownType(const Expr* e) const {
        KnownTy t;
        if (!m_scoped || !e) return t;
        switch (e->kind) {
            case ExprKind::Number: {
                auto* n = static_cast<const NumberExpr*>(e);
                if (n->isWhole || n->isInt) t.wholeLit = true;
                else { t.kind = KF64; t.floatLit = true; }
                return t;
            }
            case ExprKind::String:
                t.kind = static_cast<const StringExpr*>(e)->isChar ? KChar : KString;
                t.textLit = t.kind == KString;
                return t;
            case ExprKind::InterpString: t.kind = KString; return t;
            case ExprKind::Bool: case ExprKind::Logical: t.kind = KBool; return t;
            case ExprKind::Unary: {
                auto* u = static_cast<const UnaryExpr*>(e);
                if (u->op == Tok::Not) { t.kind = KBool; return t; }
                if (u->op == Tok::Minus || u->op == Tok::BitNot) return KnownType(u->e.get());
                return t;
            }
            case ExprKind::Cast: {
                const unsigned char k = TypeKind(static_cast<const CastExpr*>(e)->type);
                if (k != KAny && k != KInt) t.kind = (unsigned char)(k & 0x0F);
                return t;
            }
            case ExprKind::Var: {
                auto* v = static_cast<const VarExpr*>(e);
                if (v->dotted) return DottedType(v->n);
                if (const NameInfo* n = SeenInfo(v->n)) {
                    t.opt = n->optional;
                    t.cls = n->cls;
                    t.en = n->en;
                    if (t.opt.empty()) t.kind = n->kind;
                    t.dyn = (n->flags & kDynamicName) != 0;
                    t.coll = (n->flags & kListName) ? 1 : (n->flags & kMapName) ? 2 : 0;
                } else if (!m_classNames.empty() && m_names.size() > 1 && !SeenLine(v->n)) {
                    // a field read by its name in its class's method, as natively (no local may have its name)
                    if (const KnownTy* f = MemberOf(m_fieldTypes, m_classNames.back(), v->n)) return *f;
                }
                return t;
            }
            case ExprKind::Member: {
                auto* m = static_cast<const MemberExpr*>(e);
                const KnownTy o = KnownType(m->obj.get());
                if (const KnownTy* f = o.opt.empty() ? MemberOf(m_fieldTypes, o.cls, m->name) : nullptr) return *f;
                return t;
            }
            case ExprKind::Call: {
                const std::string& name = static_cast<const CallExpr*>(e)->name;
                if (name == "__enum") {   // `Color.Green` (design note 142): a case of Color
                    auto* c = static_cast<const CallExpr*>(e);
                    if (!c->args.empty())
                        if (auto* s = dynamic_cast<const StringExpr*>(c->args[0].get())) t.en = s->v;
                    return t;
                }
                if (name.compare(0, 2, "__") == 0) return t;
                const std::size_t dot = name.rfind('.');
                if (dot == std::string::npos) {
                    if (SeenLine(name)) return t;   // a variable holding a function value: its result is not known
                    if ((name == "DynamicList" || name == "DynamicMap" || name == "ParseJson") && !m_fnNames.count(name)) {
                        t.dyn = true;   // okay.dynamic's makers (design note 241)
                        return t;
                    }
                    auto top = m_resultTypes.find(std::string());
                    if (top != m_resultTypes.end()) { auto f = top->second.find(name); if (f != top->second.end()) return f->second; }
                    return t;
                }
                if (name.compare(dot + 1, std::string::npos, "Get") == 0 && name.find('.') == dot)   // `m.Get(k)`: the item
                    if (const NameInfo* n = SeenInfo(name.substr(0, dot)); n && (n->item.kind || !n->item.cls.empty()))
                        return n->item;
                const KnownTy o = DottedType(name.substr(0, dot));
                if (const KnownTy* r = o.opt.empty() ? MemberOf(m_resultTypes, o.cls, name.substr(dot + 1)) : nullptr) return *r;
                return t;
            }
            case ExprKind::MethodCall: {
                auto* m = static_cast<const MethodCallExpr*>(e);
                const KnownTy o = KnownType(m->obj.get());
                if (const KnownTy* r = o.opt.empty() ? MemberOf(m_resultTypes, o.cls, m->name) : nullptr) return *r;
                return t;
            }
            case ExprKind::New: t.cls = static_cast<const NewExpr*>(e)->type; return t;
            case ExprKind::Index: {   // an item of a list or map whose declaration names its items (design note 192)
                auto* x = static_cast<const IndexExpr*>(e);
                if (auto* v = dynamic_cast<const VarExpr*>(x->arr.get()); v && !v->dotted)
                    if (const NameInfo* n = SeenInfo(v->n); n && !(n->flags & kDynamicName)) return n->item;
                t.dyn = KnownType(x->arr.get()).dyn;   // `d["a"]`, `d[0][1]`: a dynamic (design note 241)
                return t;
            }
            case ExprKind::Ternary: {
                auto* c = static_cast<const TernaryExpr*>(e);
                const KnownTy a = KnownType(c->a.get()), b = KnownType(c->b.get());
                if (a.kind == b.kind && a.cls == b.cls && a.opt == b.opt && !a.wholeLit && !a.floatLit) return a;
                return t;
            }
            case ExprKind::Binary: {
                auto* b = static_cast<const BinaryExpr*>(e);
                const Tok o = b->op;
                if (o == Tok::Lt || o == Tok::Gt || o == Tok::Le || o == Tok::Ge || o == Tok::Eq || o == Tok::Ne || o == Tok::Is) {
                    if (auto* c = dynamic_cast<const VarExpr*>(b->l.get()); o == Tok::Lt && c && m_userClasses.count(c->n)) return t;
                    t.kind = KBool;
                    return t;
                }
                if (b->postfixUndo) return t;
                const KnownTy l = KnownType(b->l.get());
                if (o == Tok::Shl || o == Tok::Shr) return l.opt.empty() ? l : t;
                return Combined(l, KnownType(b->r.get()));
            }
            default: return t;
        }
    }
    /// "Optional<T>" when `e` is a variable declared `T?`, else "" (a name only: the callers give its place).
    std::string KnownOptional(const Expr* e) const {
        auto* v = dynamic_cast<const VarExpr*>(e);
        if (!v || v->dotted) return std::string();
        const NameInfo* n = SeenInfo(v->n);
        return n ? n->optional : std::string();
    }
    /// "Optional<T>" when `e` is any value the reader knows is a `T?` (a name, a call, a field).
    std::string KnownOptionalAny(const Expr* e) const { return KnownType(e).opt; }
    /// The exact number type of `e` when it is known: a variable's declared one, KF64 for a literal with a fraction or
    /// an exponent, a call's or field's declared type; 0 otherwise (a whole literal takes the other side's type).
    unsigned char KnownKind(const Expr* e) const {
        const KnownTy t = KnownType(e);
        return t.opt.empty() ? t.kind : (unsigned char)0;
    }
    /// The type a value of type `f` cannot be given to a place of type `to` as natively (Check.cpp Require: the same
    /// type; a whole number of one sign into one as wide or wider; float into double; a whole literal into a number;
    /// a float literal into float or double), for "expected <to>, found <it>"; "" when it can, or is not known.
    static std::string Mismatch(unsigned char to, const KnownTy& f) {
        to = (unsigned char)(to & 0x0F);
        if (!(IsExactNumberKind(to) || to == KBool)) return std::string();
        if (!f.opt.empty()) return f.opt;
        if (!f.en.empty()) return f.en;   // an enum's case is no number (design note 193)
        if (f.wholeLit) return to == KChar || to == KBool ? "int" : "";
        if (f.floatLit && IsFloatKind(to)) return std::string();
        const unsigned char k = f.kind;
        if (!k || k == KInt || k == KFloat || k == KAny || k == to) return std::string();
        if (to == KF64 && k == KF32) return std::string();
        if (IsWholeKind(to) && IsWholeKind(k) && to != KChar && k != KChar && IsUnsignedKind(to) == IsUnsignedKind(k) &&
            KindSize(k) <= KindSize(to))
            return std::string();
        return f.textLit ? "string_view" : KindWord(k);
    }
    /// What a declaration says of its name (design note 190): `long x`, `long? x`, `P p` from its type words at `typeAt`;
    /// `var x = value` the type of its value, as natively a `var` keeps the type it starts with (S-18): a whole literal
    /// an int, a float literal a double, a call or field of known type that type, `P(..)` the class.
    KnownTy DeclaredType(bool isVar, unsigned char opt, unsigned char kind, const std::string& optType, std::size_t typeAt,
                         const Expr* init) const {
        KnownTy d;
        if (!m_scoped) return d;
        if (isVar) {
            if (!init) return d;
            d = KnownType(init);
            if (d.wholeLit) d.kind = KI32;
            if (d.floatLit) d.kind = KF64;
            d.wholeLit = d.floatLit = false;
            if (!d.opt.empty()) d.kind = 0;
            return d;
        }
        if (opt) { d.opt = optType; return d; }
        d.kind = (unsigned char)(kind & 0x0F);
        d.cls = ClassAt(typeAt);
        std::size_t i = typeAt;   // `Color c`: a case of an enum of the file (design note 193)
        while (m_toks[i].type == Tok::Ident && (IsModifierWord(m_toks[i].text) || m_toks[i].text == "const")) ++i;
        if (m_toks[i].type == Tok::Ident && m_enums.count(m_toks[i].text) && m_toks[i + 1].type == Tok::Ident) d.en = m_toks[i].text;
        return d;
    }
    /// The item type of the `List<T>` or `Map<K, V>` written at `i` (after modifiers): T or V, as KnownType gives types.
    KnownTy ItemTypeAt(std::size_t i) const {
        KnownTy d;
        if (!m_scoped) return d;
        while (m_toks[i].type == Tok::Ident && (IsModifierWord(m_toks[i].text) || m_toks[i].text == "const")) ++i;
        if (m_toks[i].type != Tok::Ident || (m_toks[i].text != "List" && m_toks[i].text != "Map") || m_toks[i + 1].type != Tok::Lt)
            return d;
        std::size_t a = i + 2;
        if (m_toks[i].text == "Map") {
            while (m_toks[a].type == Tok::Ident) ++a;
            if (m_toks[a].type != Tok::Comma) return d;
            ++a;
        }
        std::size_t b = a;
        while (m_toks[b].type == Tok::Ident) ++b;
        if (b == a) return d;
        const bool optional = m_toks[b].type == Tok::Question;
        if (m_toks[b + (optional ? 1 : 0)].type != Tok::Gt) return d;
        if (optional) { d.opt = "Optional<" + Spell(a, b) + ">"; return d; }
        if (b == a + 1 && m_userClasses.count(m_toks[a].text)) { d.cls = m_toks[a].text; return d; }
        if (b == a + 1 && m_toks[a].text == "dynamic") { d.dyn = true; return d; }   // `List<dynamic>` (design note 241)
        std::string words;
        for (std::size_t k = a; k < b; ++k) words += (k > a ? " " : "") + m_toks[k].text;
        const unsigned char k = TypeKind(words);
        if (k != KAny && k != KInt) d.kind = (unsigned char)(k & 0x0F);
        return d;
    }
    // ---- What a `foreach` walks, and a dynamic's owner (design note 241), as the native checker (Check.cpp frozenAt,
    // ReadOnlyCheck, Consume): a List, a Map or a dynamic named by a variable is frozen while a `foreach` walks it, so it
    // is not changed (OS2006) or moved (OS2057) inside the loop; a dynamic in an item or a field stays with its owner
    // (OS2058: `.Copy()` makes a new one).
    struct Walked { std::string name; const NameInfo* info; int line; };
    std::vector<Walked> m_walked;
    struct WalkedScope {   // a `foreach`'s body: its source frozen while the body is read
        ParserImpl& p;
        bool on = false;
        WalkedScope(ParserImpl& parser, const Expr* source, int line) : p(parser) {
            auto* v = dynamic_cast<const VarExpr*>(source);
            const NameInfo* n = v && !v->dotted ? p.SeenInfo(v->n) : nullptr;
            if (!n || !(n->flags & (kDynamicName | kListName | kMapName))) return;
            for (const Walked& w : p.m_walked) if (w.info == n) return;   // walked already: the outer loop's line
            p.m_walked.push_back({v->n, n, line});
            on = true;
        }
        ~WalkedScope() { if (on) p.m_walked.pop_back(); }
        WalkedScope(const WalkedScope&) = delete;
        WalkedScope& operator=(const WalkedScope&) = delete;
    };
    const Walked* WalkedName(const std::string& name) const {
        if (m_walked.empty()) return nullptr;
        const NameInfo* n = SeenInfo(name);
        for (const Walked& w : m_walked) if (n && w.info == n) return &w;
        return nullptr;
    }
    /// The variable at the root of a place (`d`, `d["a"]`, `xs[i][j]`), or "".
    static std::string PlaceRoot(const Expr* e) {
        while (auto* ix = dynamic_cast<const IndexExpr*>(e)) e = ix->arr.get();
        auto* v = dynamic_cast<const VarExpr*>(e);
        return v && !v->dotted ? v->n : std::string();
    }
    /// A change of the place `e` (an assignment, a changing method's receiver): OS2006 while a `foreach` walks its root.
    void CheckWalkedChange(const Expr* e, int line, int column) const {
        if (m_walked.empty()) return;
        const std::string root = PlaceRoot(e);
        if (const Walked* w = root.empty() ? nullptr : WalkedName(root))
            throw ScriptError("error OS2006: `" + root + "` is walked by the `foreach` on line " + std::to_string(w->line) +
                              ": it cannot be changed inside that loop (its items would move)", line, column);
    }
    /// The value `e` moves where it goes (a declaration's or an assignment's value, a `return`, an `own` argument):
    /// OS2057 for a walked variable, and, when `toDynamic`, OS2058 for a dynamic in an item or a field.
    void CheckMoveOut(const Expr* e, int line, int column, bool toDynamic) const {
        if (!m_scoped || !e) return;
        if (auto* v = dynamic_cast<const VarExpr*>(e); v && !v->dotted)
            if (const Walked* w = WalkedName(v->n))
                throw ScriptError("error OS2057: `" + v->n + "` is walked by the `foreach` on line " + std::to_string(w->line) +
                                  ": its value cannot move out inside that loop", line, column);
        if (!toDynamic) return;
        const auto* v = dynamic_cast<const VarExpr*>(e);
        const bool place = dynamic_cast<const IndexExpr*>(e) || dynamic_cast<const MemberExpr*>(e) ||
                           (v && (v->dotted || !SeenLine(v->n)));   // `b.payload`, or a field by its name in a method
        if (place && KnownType(e).dyn)
            throw ScriptError("error OS2058: a dynamic cannot move out of a field, an element or a place a call lends: it "
                              "stays with its owner (put another value in its place, or call a method that takes it out; "
                              "`.Copy()` makes a new dynamic with the same contents)", line, column);
    }
    /// `xs.Push(v)` on a List, a Map or a dynamic: a changing method (natively `ref this`) is a change of xs (OS2006
    /// while a `foreach` walks it), and an item it keeps (Push, Add, Set, Insert, Enqueue: an `own` parameter) moves
    /// there (OS2057, OS2058).
    void CheckCollectionCall(const std::string& name, const CallExpr& call, const std::vector<Token>& starts, int line,
                             int column) const {
        const std::size_t dot = name.find('.');
        if (dot == std::string::npos || name.find('.', dot + 1) != std::string::npos) return;
        const std::string recv = name.substr(0, dot), method = name.substr(dot + 1);
        if (!detail::ChangesCollection(method)) return;
        const NameInfo* ni = SeenInfo(recv);
        if (!ni || !(ni->flags & (kDynamicName | kListName | kMapName))) return;
        if (const Walked* w = WalkedName(recv))
            throw ScriptError("error OS2006: `" + recv + "` is walked by the `foreach` on line " + std::to_string(w->line) +
                              ": it cannot be changed inside that loop (its items would move)", line, column);
        if (method != "Push" && method != "Add" && method != "Set" && method != "Insert" && method != "Enqueue") return;
        const bool toDynamic = (ni->flags & kDynamicName) || ni->item.dyn;
        for (std::size_t i = 0; i < call.args.size() && i < starts.size(); ++i)
            CheckMoveOut(call.args[i].get(), starts[i].line, starts[i].column, toDynamic);
    }
    /// kListName or kMapName when the type words at `i` (after modifiers) are okay.collections' `List<..>` or `Map<..>`
    /// (not `List<T>[]`), else 0 (design note 241).
    int CollectionFlag(std::size_t i) const {
        if (!m_scoped) return 0;
        while (m_toks[i].type == Tok::Ident && (IsModifierWord(m_toks[i].text) || m_toks[i].text == "const")) ++i;
        const std::size_t end = SkipTypeSuffix(i + 1);
        if (m_toks[i].type != Tok::Ident || m_toks[i + 1].type != Tok::Lt || end == i + 1 || m_toks[end - 1].type != Tok::Gt ||
            m_toks[end].type != Tok::Ident)
            return 0;
        return m_toks[i].text == "List" ? kListName : m_toks[i].text == "Map" ? kMapName : 0;
    }
    /// The name just declared holds a list or map with these items.
    void SetItemType(const std::string& name, const KnownTy& item) {
        if (!m_scoped || (!item.kind && item.cls.empty() && item.opt.empty() && !item.dyn)) return;
        auto f = m_names.back().blocks.back().find(name);
        if (f != m_names.back().blocks.back().end()) f->second.item = item;
    }
    /// The class or struct of this file named by the type words at `i` (`P p`, `const P p`; not `List<P>`), or "".
    std::string ClassAt(std::size_t i) const {
        if (!m_scoped) return std::string();
        while (m_toks[i].type == Tok::Ident && (IsModifierWord(m_toks[i].text) || m_toks[i].text == "const")) ++i;
        if (m_toks[i].type == Tok::Ident && m_userClasses.count(m_toks[i].text) && SkipTypeSuffix(i + 1) == i + 1 &&
            m_toks[i + 1].type == Tok::Ident)
            return m_toks[i].text;
        return std::string();
    }
    /// A value given to a place of type `to` (a declaration, an assignment, a condition, a `return`): OS2002 at the
    /// value's start (`at`), as natively, when its known type cannot go there (design note 190).
    void CheckValue(unsigned char to, const Expr* value, int line, int column) const {
        if (!m_scoped || !to || !value) return;
        const std::string found = Mismatch(to, KnownType(value));
        if (!found.empty())
            throw ScriptError(std::string("error OS2002: expected ") + KindWord(to) + ", found " + found, line, column);
    }
    static const char* KindWord(unsigned char k) {
        switch (k & 0x0F) {
            case KBool: return "bool"; case KString: return "string"; case KI8: return "signed char"; case KI16: return "short";
            case KI32: case KInt: return "int"; case KI64: return "long"; case KU8: return "unsigned char";
            case KU16: return "unsigned short"; case KU32: return "unsigned int"; case KU64: return "unsigned long";
            case KF32: case KFloat: return "float"; case KF64: return "double"; case KChar: return "char";
            default: return "";
        }
    }
    static bool IsFloatKind(unsigned char k) { return k == KF32 || k == KF64 || k == KFloat; }
    static bool IsWholeKind(unsigned char k) { return (k >= KI8 && k <= KU64) || k == KInt || k == KChar; }
    /// A binary operator's sides (OS2012 at the operator, as natively): a `T?` is not its item (design note 146); two
    /// sides of known types that the native compiler does not mix: a whole number and a float, a signed and an unsigned
    /// whole number, a bool before `<` (`1 < 2 < 3`) (design note 147).
    void CheckOperands(Tok op, const Token& at, const Expr* l, const Expr* r) const {
        if (!m_scoped || op == Tok::Is) return;
        const bool equality = op == Tok::Eq || op == Tok::Ne;
        const bool order = op == Tok::Lt || op == Tok::Gt || op == Tok::Le || op == Tok::Ge;
        const std::string word = OperatorWord(op);
        if (!equality) {
            std::string opt = KnownOptionalAny(l);
            if (opt.empty()) opt = KnownOptionalAny(r);
            if (!opt.empty()) throw ScriptError("error OS2012: `" + word + "` needs integers, found " + opt, at.line, at.column);
        }
        {   // an enum's case (design note 193, as natively): no arithmetic, no order, `==` only with its own enum
            const KnownTy le = KnownType(l), re = KnownType(r);
            if (!le.en.empty() || !re.en.empty()) {
                const std::string& en = le.en.empty() ? re.en : le.en;
                if (order) throw ScriptError("error OS2012: `" + word + "` does not order " + en + " values", at.line, at.column);
                const bool otherKnown = (le.en.empty() ? (le.kind || le.wholeLit || le.floatLit) : (re.kind || re.wholeLit || re.floatLit));
                if (equality && !le.en.empty() && !re.en.empty() && le.en != re.en)
                    throw ScriptError("error OS2012: `" + word + "` compares " + le.en + " and " + re.en, at.line, at.column);
                if (!equality || (le.en != re.en && otherKnown))
                    throw ScriptError("error OS2012: `" + word + "` needs integers, found " + en, at.line, at.column);
                return;
            }
        }
        if (order) {   // text before a dynamic (design note 241): natively the text side decides, and has no such order
            const KnownTy le = KnownType(l), re = KnownType(r);
            if (re.dyn && !le.dyn && le.kind == KString) {
                auto* lv = dynamic_cast<const VarExpr*>(l);
                auto* rv = dynamic_cast<const VarExpr*>(r);
                const NameInfo* ln = lv && !lv->dotted ? SeenInfo(lv->n) : nullptr;
                if (ln && (ln->flags & kOwnedText) && rv && rv->column)   // a `string`: the dynamic is no string
                    throw ScriptError("error OS2002: expected string, found dynamic", rv->line ? rv->line : at.line, rv->column);
                throw ScriptError("error OS2012: `" + word + "` compares string_view and dynamic", at.line, at.column);
            }
        }
        const unsigned char lk = KnownKindOrBool(l), rk = KnownKindOrBool(r);
        if (order && (lk == KBool || rk == KBool))
            throw ScriptError("error OS2012: `" + word + "` needs integers, found bool", at.line, at.column);
        const bool arith = op == Tok::Plus || op == Tok::Minus || op == Tok::Star || op == Tok::Slash || op == Tok::Percent;
        const bool bits = op == Tok::BitAnd || op == Tok::BitOr || op == Tok::BitXor;
        // a char or a bool is no number to `+ - * / % & | ^` (design note 190, as natively: Check.cpp Unify)
        if (arith || bits)
            for (const unsigned char k : {lk, rk})
                if (k == KChar || (k == KBool && arith))
                    throw ScriptError("error OS2012: `" + word + "` needs integers, found " + KindWord(k), at.line, at.column);
        if (!arith && !equality && !order) return;
        // a whole literal takes the other side's type, except beside a float literal in a comparison (`1 == 1.0`) and
        // beside a char (`c == 97` compares char and int)
        const bool lw = IsWholeLiteral(l), rw = IsWholeLiteral(r);
        const unsigned char a = lk ? lk : (lw && !arith && ((rk == KF64 && IsFloatLiteral(r)) || rk == KChar)) ? (unsigned char)KI32 : (unsigned char)0;
        const unsigned char b = rk ? rk : (rw && !arith && ((lk == KF64 && IsFloatLiteral(l)) || lk == KChar)) ? (unsigned char)KI32 : (unsigned char)0;
        if (!a || !b) return;
        if ((a == KChar) != (b == KChar) && (IsWholeKind(a) || IsFloatKind(a)) && (IsWholeKind(b) || IsFloatKind(b)))
            throw ScriptError("error OS2012: `" + word + "` compares " + KindWord(a) + " and " + KindWord(b), at.line, at.column);
        if ((IsWholeKind(a) && IsFloatKind(b)) || (IsFloatKind(a) && IsWholeKind(b))) {
            throw ScriptError("error OS2012: `" + word + "` " + (arith ? "mixes " : "compares ") + KindWord(a) + " and " +
                              KindWord(b) + (arith ? ": convert one side with `as`" : ""), at.line, at.column);
        }
        if (IsWholeKind(a) && IsWholeKind(b) && a != KChar && b != KChar && IsUnsignedKind(a) != IsUnsignedKind(b))
            throw ScriptError("error OS2012: `" + word + "` mixes " + KindWord(a) + " and " + KindWord(b) +
                              ": convert one side with `as`", at.line, at.column);
    }
    static bool IsUnsignedKind(unsigned char k) { return k >= KU8 && k <= KU64; }
    static bool IsWholeLiteral(const Expr* e) {
        if (auto* u = dynamic_cast<const UnaryExpr*>(e); u && u->op == Tok::Minus) e = u->e.get();
        auto* n = dynamic_cast<const NumberExpr*>(e);
        return n && (n->isWhole || n->isInt);
    }
    static bool IsFloatLiteral(const Expr* e) {
        if (auto* u = dynamic_cast<const UnaryExpr*>(e); u && u->op == Tok::Minus) e = u->e.get();
        auto* n = dynamic_cast<const NumberExpr*>(e);
        return n && !n->isWhole && !n->isInt;
    }
    /// KnownKind, and KBool for a comparison, `!`, `&&`, `||` or a name declared `bool`.
    unsigned char KnownKindOrBool(const Expr* e) const {
        if (auto* b = dynamic_cast<const BinaryExpr*>(e)) {
            const Tok o = b->op;
            if (auto* c = dynamic_cast<const VarExpr*>(b->l.get()); o == Tok::Lt && c && m_userClasses.count(c->n))
                return 0;   // `Box<long> { .. }` read as comparisons: the later "is a type" error says what it is
            if (o == Tok::Lt || o == Tok::Gt || o == Tok::Le || o == Tok::Ge || o == Tok::Eq || o == Tok::Ne) return KBool;
        }
        if (dynamic_cast<const LogicalExpr*>(e) || dynamic_cast<const BoolExpr*>(e)) return KBool;
        if (auto* u = dynamic_cast<const UnaryExpr*>(e); u && u->op == Tok::Not) return KBool;
        return KnownKind(e);
    }
    static std::string OperatorWord(Tok op) {
        switch (op) {
            case Tok::Plus: return "+"; case Tok::Minus: return "-"; case Tok::Star: return "*"; case Tok::Slash: return "/";
            case Tok::Percent: return "%"; case Tok::BitAnd: return "&"; case Tok::BitOr: return "|"; case Tok::BitXor: return "^";
            case Tok::Shl: return "<<"; case Tok::Shr: return ">>"; case Tok::Lt: return "<"; case Tok::Gt: return ">";
            case Tok::Le: return "<="; case Tok::Ge: return ">="; case Tok::Eq: return "=="; case Tok::Ne: return "!=";
            default: return "?";
        }
    }
    /// `a +% b` (`word` "+%"): a float side is OS2012 while reading where its type is known, as natively.
    void CheckWrapping(const std::string& word, const Token& at, const Expr* l, const Expr* r) const {
        if (!m_scoped) return;
        CheckOperandsWord(word, at, l, r);
        const unsigned char lk = KnownKind(l), rk = KnownKind(r);
        if ((IsWholeKind(lk) && IsFloatKind(rk)) || (IsFloatKind(lk) && IsWholeKind(rk)))
            throw ScriptError("error OS2012: `" + word + "` mixes " + KindWord(lk) + " and " + KindWord(rk) +
                              ": convert one side with `as`", at.line, at.column);
        if (IsFloatKind(lk) || IsFloatKind(rk))
            throw ScriptError("error OS2012: `" + word + "` wraps whole numbers, found " + KindWord(IsFloatKind(lk) ? lk : rk) +
                              " (write `" + word.substr(0, 1) + "` for float and double)", at.line, at.column);
    }
    void CheckOperandsWord(const std::string& word, const Token& at, const Expr* l, const Expr* r) const {
        std::string opt = KnownOptionalAny(l);
        if (opt.empty()) opt = KnownOptionalAny(r);
        if (!opt.empty()) throw ScriptError("error OS2012: `" + word + "` needs integers, found " + opt, at.line, at.column);
    }
    /// A `T?` where its item type `kind` is wanted (a declaration, an assignment, a condition): OS2002 at the value.
    void CheckNotOptional(unsigned char kind, const Expr* value) const {
        if (!m_scoped || !kind) return;
        const std::string opt = KnownOptional(value);
        if (opt.empty()) return;
        auto* v = static_cast<const VarExpr*>(value);
        throw ScriptError(std::string("error OS2002: expected ") + KindWord(kind) + ", found " + opt, v->line, v->column);
    }
    /// "Optional<T>" for the `T?` type at m_pos (OptionalKindAhead's), for messages.
    std::string OptionalTypeAhead() const {
        std::vector<std::size_t> starts, ends;
        for (std::size_t i = m_pos; m_toks[i].type == Tok::Ident && m_toks[i].line == m_toks[m_pos].line;) {
            const std::size_t next = SkipTypeSuffix(i + 1);
            starts.push_back(i);
            ends.push_back(next);
            i = next;
        }
        if (starts.size() < 2) return std::string();
        const std::size_t t = starts.size() - 2;
        std::size_t from = starts[t];
        if (t > 0 && ends[t - 1] == starts[t] && (m_toks[starts[t - 1]].text == "signed" || m_toks[starts[t - 1]].text == "unsigned"))
            from = starts[t - 1];
        return "Optional<" + Spell(from, ends[t] - 1) + ">";
    }
    /// A `string_view` among the type words from token `from` to the name at `name` (a view, design note 146).
    bool ViewTypeAt(std::size_t from, std::size_t name) const {
        for (std::size_t i = from; i < name && i < m_toks.size(); ++i)
            if (m_toks[i].type == Tok::Ident && m_toks[i].text == "string_view") return true;
        return false;
    }
    /// A block's scope while it is read (also a loop's head, a `catch` and a `switch` case).
    struct BlockScope {
        ParserImpl& p;
        explicit BlockScope(ParserImpl& q) : p(q) { p.m_names.back().blocks.emplace_back(); }
        ~BlockScope() {
            NameScopes& s = p.m_names.back();
            for (const auto& kv : s.blocks.back()) s.left[kv.first] = kv.second.line;
            s.blocks.pop_back();
        }
    };
    /// A function's, method's or lambda's names while its parameters and body are read.
    struct BodyScope {
        ParserImpl& p;
        BodyScope(ParserImpl& q, bool lambda) : p(q) { p.m_names.emplace_back(); p.m_names.back().lambda = lambda; }
        ~BodyScope() { p.m_names.pop_back(); }
    };
    /// A name read: OS2001 when it was declared only in blocks that have ended (natively the name is unknown there).
    void NoteRead(const std::string& written, int line, int column) const {   // const: m_freeReads is a record
        if (!m_scoped || written.compare(0, 5, "this.") == 0) return;
        const std::size_t dot = written.find('.');
        const std::string name = dot == std::string::npos ? written : written.substr(0, dot);
        if (!m_borrowing.empty() && !IsHiddenName(name) && name != "this") NoteBorrow(name);   // design note 237
        if (IsHiddenName(name) || name == "this" || SeenLine(name)) return;
        if (m_fnNames.count(name) || m_userClasses.count(name) || m_enums.count(name)) return;
        for (std::size_t b = m_names.size(); b-- > 0;) {
            if (m_names[b].left.count(name))
                throw ScriptError("error OS2001: unknown name `" + name + "`", line, column);
            if (!m_names[b].lambda) break;
        }
        // a function's name the function itself does not declare: the top level's, checked when the file is read (a
        // variable of a top-level block that has ended is unknown there too; design note 192)
        if (m_names.size() > 1 && !(!m_classNames.empty() && MemberOf(m_fieldTypes, m_classNames.back(), name)))
            m_freeReads.push_back({name, line, column});
    }
    struct FreeRead { std::string name; int line, column; };
    mutable std::vector<FreeRead> m_freeReads;
    /// After the file is read: a function reading a variable that only a top-level block that has ended declared
    /// (`if (c) { long y = 2 }`, then `return y` in a function) is OS2001, as natively (design note 192).
    void CheckFreeReads() const {
        if (!m_scoped) return;
        const NameScopes& top = m_names[0];
        const FreeRead* first = nullptr;
        for (const FreeRead& r : m_freeReads)
            if (top.left.count(r.name) && !top.blocks[0].count(r.name) && !m_fnNames.count(r.name) &&
                (!first || r.line < first->line || (r.line == first->line && r.column < first->column)))
                first = &r;
        if (first) throw ScriptError("error OS2001: unknown name `" + first->name + "`", first->line, first->column);
        // a variable of the top-level code read or changed in a function: natively it is a local of the program's `main`,
        // which no function sees (OS2112; design note 237). A `const`, a function, a type and an event's own handlers
        // are not variables.
        for (const FreeRead& r : m_freeReads)
            if (!m_importedModule && top.blocks[0].count(r.name) && !m_fnNames.count(r.name) && !m_topConsts.count(r.name) &&
                (!first || r.line < first->line || (r.line == first->line && r.column < first->column)))
                first = &r;
        if (first)
            throw ScriptError("error OS2112: `" + first->name + "` is a variable of the program's top-level code; a function "
                              "cannot use it: pass it as a parameter, or make it a `const`", first->line, first->column);
    }

    std::vector<Token> m_toks;
    std::size_t m_pos = 0;
    int m_nesting = 0;                                      // ParseUnary recursion depth
    int m_fnKind = 0;          // the body being read: 0 the top level, 1 a function or lambda, 2 an async function
    bool m_asyncNext = false;  // the next ParseParamsAndBody reads an async function's body
    // ---- `T?` and `match` (design note 138) ----
    unsigned char m_resultOptional = 0;   // the body being read gives a `T?`: its byte (kOptionalItems | kind), else 0
    unsigned char m_returnKind = 0;       // the body being read gives this type (`-> long`), else 0 (design note 190)
    unsigned char m_nextResult = 0;       // ParseResultType's `T?` byte for the body ParseParamsAndBody reads next
    std::vector<StmtPtr> m_hoists;        // declarations the statement being read needs first (ParseStatement)
    std::vector<std::pair<std::string, std::string>> m_renames;   // a pattern's name -> its hidden local, innermost last
    int m_hidden = 0;                     // hidden locals made for patterns and `match`
    std::vector<std::string> m_loopNames;   // the named loops around the statement being read (design note 141)
    std::vector<PendingBind> m_binds;     // `x is Has(v)` names not yet taken by an `if` or `while` condition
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
    struct ItemScope {   // a function's or lambda's names: their item types, and its constant arrays (design note 155)
        ParserImpl& p;
        explicit ItemScope(ParserImpl& parser) : p(parser) { p.m_itemVars.emplace_back(); p.m_consts.emplace_back(); }
        ~ItemScope() { p.m_itemVars.pop_back(); p.m_consts.pop_back(); }
    };
    // `const long K = 3` and `const int[] K = [..]` (design note 155; C-1, C-2): the constants each function scope
    // declares (1 a value, 2 an array), innermost last
    std::vector<std::map<std::string, int>> m_consts{1};
    // What the name `n` is where it is read: 2 a constant array, 1 another constant, 0 a variable of this program
    // (declared in a scope: a parameter, `var`, a typed declaration), -1 not declared here (a function, an enum, a
    // global set by assignment, the VM's library). `level` gets the scope that declares it (0 the top level).
    int NameIsConst(const std::string& n, std::size_t* level = nullptr) const {
        for (std::size_t i = m_itemVars.size(); i-- > 0;) {
            if (i < m_consts.size()) {
                auto c = m_consts[i].find(n);
                if (c != m_consts[i].end()) { if (level) *level = i; return c->second; }
            }
            if (m_itemVars[i].count(n)) { if (level) *level = i; return 0; }
        }
        return -1;
    }
    bool IsConstArray(const std::string& n) const { return NameIsConst(n) == 2; }
    // The first name in `e` that is a variable of this program (NameIsConst 0), for a value that must be known while
    // compiling; `local` is set when some name in `e` is declared inside a function (it can't be checked early).
    const VarExpr* VariableIn(const Expr* e, bool& local) const {
        if (!e) return nullptr;
        if (auto* v = dynamic_cast<const VarExpr*>(e)) {
            const std::string root = v->n.substr(0, v->n.find('.'));
            std::size_t level = 0;
            const int k = NameIsConst(root, &level);
            if (k >= 0 && level > 0) local = true;
            return k == 0 ? v : nullptr;
        }
        if (auto* b = dynamic_cast<const BinaryExpr*>(e)) {
            if (auto* x = VariableIn(b->l.get(), local)) return x;
            return VariableIn(b->r.get(), local);
        }
        if (auto* l = dynamic_cast<const LogicalExpr*>(e)) {
            if (auto* x = VariableIn(l->l.get(), local)) return x;
            return VariableIn(l->r.get(), local);
        }
        if (auto* u = dynamic_cast<const UnaryExpr*>(e)) return VariableIn(u->e.get(), local);
        if (auto* t = dynamic_cast<const TernaryExpr*>(e)) {
            if (auto* x = VariableIn(t->cond.get(), local)) return x;
            if (auto* x = VariableIn(t->a.get(), local)) return x;
            return VariableIn(t->b.get(), local);
        }
        if (auto* c = dynamic_cast<const CastExpr*>(e)) return VariableIn(c->e.get(), local);
        if (auto* c = dynamic_cast<const CallExpr*>(e)) {
            for (const ExprPtr& a : c->args)
                if (auto* x = VariableIn(a.get(), local)) return x;
            return nullptr;
        }
        if (auto* ix = dynamic_cast<const IndexExpr*>(e)) {
            if (auto* x = VariableIn(ix->arr.get(), local)) return x;
            return VariableIn(ix->index.get(), local);
        }
        if (auto* m = dynamic_cast<const MemberExpr*>(e)) return VariableIn(m->obj.get(), local);
        if (auto* m = dynamic_cast<const MethodCallExpr*>(e)) {
            if (auto* x = VariableIn(m->obj.get(), local)) return x;
            for (const ExprPtr& a : m->args)
                if (auto* x = VariableIn(a.get(), local)) return x;
        }
        return nullptr;
    }
    // `const` declared at m_pos's statement (`const long K = v`, `const int[] K = [..]`): what natively is refused
    // about its value (design note 155): a variable in it (OS2112 at the top level, OS2020 in a function), a list,
    // map or object (OS2002), a constant array that is not a literal or is empty (OS2020).
    void CheckConstValue(const std::string& name, bool isArray, const Expr* init, const Token& at) const {
        if (!init) return;
        if (isArray) {
            auto* a = dynamic_cast<const ArrayExpr*>(init);
            if (!a && !IsCallOf(init, "__fixed_array"))
                throw ScriptError("error OS2020: `const T[] " + name + "` takes its length from an array literal `[...]`; "
                                  "with any other value write the length: `const T[N] " + name + "`", at.line, at.column);
            if (a && a->elems.empty())
                throw ScriptError("error OS2020: a constant array holds at least one item", at.line, at.column);
        } else {
            const char* what = dynamic_cast<const ArrayExpr*>(init) ? "a list or an array"
                             : dynamic_cast<const MapExpr*>(init) ? "a map"
                             : dynamic_cast<const NewExpr*>(init) ? "an object" : nullptr;
            if (what)
                throw ScriptError(std::string("error OS2002: a constant is a number, a bool, a char or a string_view, not ") +
                                  what, at.line, at.column);
        }
        bool local = false;
        if (const VarExpr* v = VariableIn(init, local)) {
            const std::string n = v->n.substr(0, v->n.find('.'));
            if (m_fnKind == 0)
                throw ScriptError("error OS2112: `" + n + "` is a variable of the program's top-level code; a function "
                                  "cannot use it: pass it as a parameter, or make it a `const`", at.line, at.column);
            throw ScriptError("error OS2020: `" + name + "` needs a value known while compiling", at.line, at.column);
        }
    }
    // ---- `const assert(condition, "message")` (design note 155; C-7) ----
    // The checks that do not depend on a function's own names, run before the program's other statements, after its
    // top-level constants (as natively they are checked while compiling); the rest run where they stand.
    std::vector<StmtPtr> m_constAsserts;
    bool ConstAssertAhead() const {
        return Check(Tok::Ident) && Peek().text == "const" && m_toks[m_pos + 1].type == Tok::Ident &&
               m_toks[m_pos + 1].text == "assert" && m_toks[m_pos + 2].type == Tok::LParen &&
               m_toks[m_pos + 1].line == Peek().line;
    }
    StmtPtr ParseConstAssert() {
        const Token at = Peek();
        m_pos += 3;   // const assert (
        const Token& condAt = Peek();
        ExprPtr cond = ParseExpression();
        ExprPtr message;
        if (Match(Tok::Comma)) {
            const Token& m = Peek();
            if (m.type != Tok::String)
                throw ScriptError("error OS1002: expected the message of `const assert`, a text in quotes (`const assert("
                                  "SIZE == 8, \"SIZE must be 8\")`), found " + GotText(), m.line, m.column);
            message = std::make_unique<StringExpr>(m_toks[m_pos++].text);
        }
        Expect(Tok::RParen, "')'");
        EndStatement();
        bool local = false;
        if (const VarExpr* v = VariableIn(cond.get(), local))
            throw ScriptError("error OS2262: `const assert` is checked while compiling, and `" + v->n.substr(0, v->n.find('.')) +
                              "` is a variable: its value is only known when the program runs (use constants, or `if` and "
                              "`panic`)", condAt.line, condAt.column);
        auto call = std::make_unique<CallExpr>("__const_assert");
        call->line = at.line;
        call->args.push_back(std::move(cond));
        if (message) call->args.push_back(std::move(message));
        auto st = std::make_unique<ExprStmt>(std::move(call));
        st->line = at.line;
        st->column = condAt.column;
        if (local || !m_fnTypeParams.empty()) return st;   // checked where it stands
        m_constAsserts.push_back(std::move(st));
        return std::make_unique<BlockStmt>();
    }
    // The name at the root of an assignment target (`K[0]`, `K[i].x`), if it is a constant array.
    /// The item type's words of the read-only slice (`const T[]`, a parameter or a field of the file's struct) whose
    /// item the target `e` names (`xs[i]`, `w.items[i]`, `xs[i].f`), or "" (design note 212).
    std::string ReadOnlySliceTarget(const Expr* e) const {
        if (!m_scoped) return std::string();
        for (;;) {
            if (auto* ix = dynamic_cast<const IndexExpr*>(e)) {
                const Expr* a = ix->arr.get();
                if (auto* v = dynamic_cast<const VarExpr*>(a)) {
                    if (!v->dotted) {
                        if (const NameInfo* ni = SeenInfo(v->n); ni && (ni->flags & kReadOnlySlice)) {
                            auto it = m_roSliceNames.find(v->n);
                            return it != m_roSliceNames.end() ? it->second : std::string("T");
                        }
                    } else {
                        const std::size_t dot = v->n.rfind('.');
                        const KnownTy o = DottedType(v->n.substr(0, dot));
                        if (const std::string* f = RoField(o.cls, v->n.substr(dot + 1))) return *f;
                    }
                } else if (auto* m = dynamic_cast<const MemberExpr*>(a)) {
                    const KnownTy o = KnownType(m->obj.get());
                    if (const std::string* f = RoField(o.cls, m->name)) return *f;
                }
                e = a;
                continue;
            }
            if (auto* m = dynamic_cast<const MemberExpr*>(e)) { e = m->obj.get(); continue; }
            return std::string();
        }
    }
    const std::string* RoField(std::string cls, const std::string& name) const {
        for (int hops = 0; !cls.empty() && hops < 16; ++hops) {
            auto c = m_roFields.find(cls);
            if (c != m_roFields.end()) { auto f = c->second.find(name); if (f != c->second.end()) return &f->second; }
            auto b = m_classBase.find(cls);
            if (b == m_classBase.end()) break;
            cls = b->second;
        }
        return nullptr;
    }
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> m_roFields;   // class -> field -> T
    std::unordered_map<std::string, std::string> m_roSliceNames;   // a `const T[]` parameter -> T (last declared)
    /// An assignment of any kind comes next (`=`, `+=` and the others, `++`, `--`, `??=`, a bit or wrapping assignment):
    /// the place just read is changed.
    bool ChangeAhead() {
        return BitAssignAhead() != Tok::End || WrappingAhead(true) || Check(Tok::Assign) || Check(Tok::PlusEq) ||
               Check(Tok::MinusEq) || Check(Tok::StarEq) || Check(Tok::SlashEq) || Check(Tok::PercentEq) ||
               Check(Tok::Inc) || Check(Tok::Dec) || Check(Tok::QuestionQuestionEq);
    }
    const VarExpr* ConstArrayTarget(const Expr* e) const {
        bool step = false;
        for (;;) {
            if (auto* ix = dynamic_cast<const IndexExpr*>(e)) { e = ix->arr.get(); step = true; }
            else if (auto* m = dynamic_cast<const MemberExpr*>(e)) { e = m->obj.get(); step = true; }
            else break;
        }
        auto* v = dynamic_cast<const VarExpr*>(e);
        return step && v && !v->dotted && IsConstArray(v->n) ? v : nullptr;
    }
    int m_stmtNesting = 0;                                  // statement / block / lambda recursion depth
    int m_unpackLoops = 0;                                  // hidden variables of `for [a, b] in xs` loops
    int m_rangeLoops = 0;                                   // hidden variables of `for i in a..b` and `repeat n`
    bool m_rangeHead = false;                               // reading what a loop walks: `a..b` may follow
    bool m_loopSource = false;                              // reading what a foreach walks: a query view may end it
    int m_operators = 0;                                    // binary operators in this expression
    std::set<std::string> m_enums;                          // enum type names
    std::set<std::string> m_userClasses;                    // plain classes (no base), from the prepass
    // design note 153: generic functions and structs (name -> type parameter names), and the type parameters of the
    // function whose body is being read
    std::unordered_map<std::string, std::vector<std::string>> m_genericFns, m_genericClasses;
    std::vector<std::string> m_fnTypeParams;
    std::vector<FunctionDecl::TypeParam> m_classTypeParams;   // those of the struct or class being read
    std::set<std::string> m_interfaces;                     // interface names (design note 156)
    std::unordered_map<std::string, UserClass> m_classes;
    std::vector<Diagnostic> m_semantic;               // type mistakes found while parsing
    std::unordered_map<std::string, double> m_enumValues;   // "State.Run" -> 1
    // design note 154: each enum's cases, the types of the values a case carries, and the enum's type parameters
    struct EnumCase { std::string name; double value = 0; std::vector<std::string> types; bool hasValues = false; int line = 0, column = 0; };
    struct EnumInfo { std::vector<std::string> typeParams; std::vector<EnumCase> cases; bool hasData = false; };
    std::unordered_map<std::string, EnumInfo> m_enumInfo;
    const EnumCase* FindCase(const std::string& qualified) const {
        const std::size_t dot = qualified.rfind('.');
        if (dot == std::string::npos) return nullptr;
        auto it = m_enumInfo.find(qualified.substr(0, dot));
        if (it == m_enumInfo.end()) return nullptr;
        for (const EnumCase& c : it->second.cases)
            if (c.name == qualified.substr(dot + 1)) return &c;
        return nullptr;
    }
    std::unordered_map<std::string, int> m_methodLines;   // "Class.Method" -> the line it is written on (OS2004)
    std::unique_ptr<ScriptError> m_aliasError;              // a type alias's mistake, thrown when the program is parsed
};


Parser::Parser(std::vector<Token> toks) : m_impl(std::make_unique<ParserImpl>(std::move(toks))) {}
Parser::~Parser() = default;
void Parser::ParseProgram(Program& out) {
    std::vector<StmtPtr> top = m_impl->ParseProgram(out.functions);
    for (auto& s : top) out.top.push_back(std::move(s));
    for (auto& kv : m_impl->TakeClasses()) out.classes[kv.first] = std::move(kv.second);
    if (m_impl->m_scoped) {
        m_impl->CheckCallArguments(out.functions);   // design note 146
        m_impl->CheckPendingFits();   // design note 241
        m_impl->CheckFreeReads();   // design note 192
        CheckSetBeforeUse(out);   // the typed number model: OS2007 as natively (design note 145)
    }
    CollectLocalNames(out);
}
std::vector<Diagnostic> Parser::ParseProgramRecovering() { return m_impl->ParseProgramRecovering(); }
ExprPtr Parser::ParseExpression() { return m_impl->ParseExpression(); }
bool Parser::AtEnd() const { return m_impl->AtEnd(); }

std::string ReadBuildFlag(const std::string& text, std::string& name, std::string& value) {
    const std::size_t eq = text.find('=');
    name = text.substr(0, eq);
    value = eq == std::string::npos ? "true" : text.substr(eq + 1);
    bool plain = !name.empty() && !std::isdigit(static_cast<unsigned char>(name[0]));
    for (char ch : name) plain = plain && (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_');
    if (!plain) return "-D needs a constant's name: -D NAME=VALUE";
    static const char* const builtin[] = {"os", "arch", "release", "debug", "panic_hook", "object", "freestanding", "hosted"};
    for (const char* b : builtin)
        if (name == b) return "-D " + name + ": `" + name + "` is a build constant the compiler sets";
    return std::string();
}

bool& ParsingImportedModule() {
    thread_local bool on = false;
    return on;
}
std::map<std::string, std::string>& NextProgramBuildFlags() {
    static std::map<std::string, std::string> flags;
    return flags;
}

namespace {
// `-D NAME=VALUE` for the script VM (design note 195): the value tokens of the top-level `const [type] NAME = ..` become
// VALUE's, at the place of the value written there (where a value that does not suit the type is reported).
void ApplyBuildFlags(std::vector<Token>& toks, const std::map<std::string, std::string>& flags) {
    std::set<std::string> used;
    int depth = 0;
    for (std::size_t i = 0; i < toks.size(); ++i) {
        const Tok t = toks[i].type;
        if (t == Tok::LBrace) ++depth;
        else if (t == Tok::RBrace) --depth;
        if (depth != 0 || t != Tok::Ident || toks[i].text != "const") continue;
        if (i > 0 && toks[i - 1].line == toks[i].line && toks[i - 1].text != "public") continue;
        std::size_t n = i + 1;
        while (n + 1 < toks.size() && toks[n].type == Tok::Ident && toks[n + 1].type == Tok::Ident && toks[n + 1].line == toks[i].line) ++n;
        if (n + 1 >= toks.size() || toks[n].type != Tok::Ident || toks[n + 1].type != Tok::Assign) continue;
        auto f = flags.find(toks[n].text);
        if (f == flags.end()) continue;
        used.insert(f->first);
        const std::size_t from = n + 2;
        if (from >= toks.size() || toks[from].type == Tok::End) continue;
        std::size_t to = from;
        int parens = 0;
        for (; to < toks.size() && toks[to].type != Tok::End; ++to) {
            if (to > from && toks[to].line != toks[from].line && parens == 0) break;
            if (toks[to].type == Tok::Semicolon && parens == 0) break;
            if (toks[to].type == Tok::LParen || toks[to].type == Tok::LBracket) ++parens;
            else if (toks[to].type == Tok::RParen || toks[to].type == Tok::RBracket) --parens;
        }
        std::vector<Token> value;
        if (BuildFlagValueKind(f->second) == 3) {
            Token s = toks[from];
            s.type = Tok::String;
            s.text = f->second;
            s.number = 0.0;
            s.isLong = s.isFloat = s.suffix = false;
            value.push_back(s);
        } else {
            value = Lexer(f->second).Scan();
            if (!value.empty() && value.back().type == Tok::End) value.pop_back();
            for (Token& v : value) { v.line = toks[from].line; v.column = toks[from].column; }
        }
        toks.erase(toks.begin() + (std::ptrdiff_t)from, toks.begin() + (std::ptrdiff_t)to);
        toks.insert(toks.begin() + (std::ptrdiff_t)from, value.begin(), value.end());
        i = from + value.size() - 1;
    }
    for (const auto& f : flags)
        if (!used.count(f.first))
            throw ScriptError("error OS2099: `-D " + f.first + "`: the program has no top-level `const " + f.first + "` to set", 1, 1);
}
} // namespace

// okay.dynamic's two enums, DynamicKind (what Kind() gives) and JsonError (what ParseJson throws), for a file that uses
// `dynamic` or one of okay.dynamic's names (design note 236): read as if the file declared them, after its last line, so
// `DynamicKind.Long`, `catch (JsonError e)` and `match` on its case work as natively (the compiler loads okay.dynamic
// when a file writes the word). A file that declares one of them itself keeps its own.
static void AddDynamicDeclarations(std::vector<Token>& toks) {
    static const std::set<std::string> uses = {"dynamic", "DynamicKind", "JsonError", "ParseJson", "DynamicList",
                                               "DynamicMap", "DescribeJsonError"};
    bool used = false;
    for (std::size_t i = 0; i < toks.size(); ++i) {
        if (toks[i].type != Tok::Ident) continue;
        if (toks[i].text == "enum" && i + 1 < toks.size() &&
            (toks[i + 1].text == "DynamicKind" || toks[i + 1].text == "JsonError"))
            return;
        used = used || uses.count(toks[i].text);
    }
    if (!used || toks.empty() || toks.back().type != Tok::End) return;
    static const char* const kText =
        "enum DynamicKind {\n    Null, Bool, Long, Double, Text, List, Map\n}\n"
        "enum JsonError {\n    Invalid(long line, long column, string_view reason)\n}\n";
    std::vector<Token> more = Lexer(kText).Scan();
    if (!more.empty() && more.back().type == Tok::End) more.pop_back();
    int last = 0;
    for (const Token& t : toks) last = t.line > last ? t.line : last;
    for (Token& t : more) t.line += last;
    toks.insert(toks.end() - 1, more.begin(), more.end());
}

void ParseSource(const std::string& source, Program& out) {
    std::vector<Token> toks;
    const std::map<std::string, std::string> flags = std::exchange(NextProgramBuildFlags(), {});
    try {
        Lexer lx(source);
        toks = lx.Scan();
        if (!flags.empty()) ApplyBuildFlags(toks, flags);
        AddDynamicDeclarations(toks);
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
        AddDynamicDeclarations(toks);
    } catch (const ScriptError& e) {
        return {Diagnostic{e.line, e.what(), 0, e.column}};
    } catch (const std::exception& e) {
        return {Diagnostic{0, std::string("bad number: ") + e.what(), 0, 0}};
    }
    Parser p(std::move(toks));
    return p.ParseProgramRecovering();
}

} // namespace okayscript
