// `okayscript fmt` (Format.hpp). Our own code, written from the layout rules in Format.hpp and the lexer's token rules
// (okayscript/src/Lexer.cpp: where strings, comments, names and numbers start and end).
#include "Format.hpp"

#include "Diag.hpp"
#include "ModuleParser.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace okayscript {
namespace native {
namespace {

// ---- Pieces: the source cut where the lexer would cut it, comments kept, each with the whitespace before it.

enum class PK { Word, Number, String, LineComment, BlockComment, Punct };

struct Piece {
    PK kind = PK::Punct;
    std::string text;
    int newlines = 0;     // line ends between the piece before and this one
    std::string gap;      // the spaces and tabs before it on its line
    bool multiLine = false;
    bool unary = false;   // Punct `+ - * &` used as a prefix operator
    bool lineStart = false;  // ... first on its line: `x = x` then `+ 10` may be a sum, so its spacing is kept
    bool condClose = false;  // the `)` that ends the condition of `if (...)`, `while (...)` and the like: a value follows
    bool headEnd = false;    // the last piece of a `for i in a..b` head that ends its line: the body is on the next line
};

bool IsWordStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool IsWordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool IsDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

// The operators, longest first (the lexer's own set, plus `+%`, `-%`, `*%` and their `=` forms, which the parser reads
// from two tokens side by side and which must stay side by side).
const char* const kOps[] = {"...", "..=", "..", "+%=", "-%=", "*%=", "?\?=", "+%", "-%", "*%", "??", "?.", "->", "=>", "==", "!=", "<=",
                            ">=", "&&", "||", "++", "--", "+=", "-=", "*=", "/=", "%=", "+", "-", "*", "/", "%",
                            "^", "~", "(", ")", "{", "}", "[", "]", "?", ":", ",", ";", ".", "=", "!", "<", ">",
                            "&", "|", "@"};

bool Scan(const std::string& s, std::vector<Piece>& out, std::string& why) {
    std::size_t i = 0;
    int newlines = 0;
    std::string gap;
    auto push = [&](PK k, std::size_t start) {
        Piece p;
        p.kind = k;
        p.text = s.substr(start, i - start);
        p.newlines = newlines;
        p.gap = gap;
        p.multiLine = p.text.find('\n') != std::string::npos;
        out.push_back(std::move(p));
        newlines = 0;
        gap.clear();
    };
    while (i < s.size()) {
        const char c = s[i];
        if (c == '\n') {
            ++newlines;
            gap.clear();
            ++i;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            if (c != '\r') gap += c;
            ++i;
            continue;
        }
        const std::size_t start = i;
        auto at = [&](std::size_t k) { return k < s.size() ? s[k] : '\0'; };
        if ((c == '/' && at(i + 1) == '/') || c == '#') {
            while (i < s.size() && s[i] != '\n') ++i;
            while (i > start && (s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '\r')) --i;  // not its trailing spaces
            push(PK::LineComment, start);
            while (i < s.size() && s[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && at(i + 1) == '*') {
            i += 2;
            while (i < s.size() && !(s[i] == '*' && at(i + 1) == '/')) ++i;
            i = std::min(s.size(), i + 2);
            push(PK::BlockComment, start);
            continue;
        }
        if (IsDigit(c) || (c == '.' && IsDigit(at(i + 1)) && (out.empty() || out.back().text != "."))) {
            const bool hex = c == '0' && (at(i + 1) == 'x' || at(i + 1) == 'X');
            while (i < s.size() && (IsWordChar(s[i]) || (s[i] == '.' && at(i + 1) != '.') ||
                                    (!hex && (s[i] == '+' || s[i] == '-') && (s[i - 1] == 'e' || s[i - 1] == 'E') &&
                                     IsDigit(at(i + 1)))))
                ++i;
            push(PK::Number, start);
            continue;
        }
        if (IsWordStart(c)) {
            while (i < s.size() && IsWordChar(s[i])) ++i;
            while (at(i) == '.' && IsWordStart(at(i + 1))) {  // dotted names are one token (Lexer::Ident)
                ++i;
                while (i < s.size() && IsWordChar(s[i])) ++i;
            }
            push(PK::Word, start);
            continue;
        }
        const bool interp = c == '$';
        if ((c == '"' || interp) && at(i + interp) == '"' && at(i + interp + 1) == '"' && at(i + interp + 2) == '"' &&
            (interp || c == '"')) {
            i += interp + 3;
            while (i < s.size() && !(s[i] == '"' && at(i + 1) == '"' && at(i + 2) == '"')) ++i;
            if (i >= s.size()) {
                why = "a \"\"\" string has no end";
                return false;
            }
            i += 3;
            push(PK::String, start);
            continue;
        }
        if (c == '"') {
            ++i;
            while (i < s.size() && s[i] != '"') i += s[i] == '\\' ? 2 : 1;
            if (i >= s.size()) {
                why = "a string has no end";
                return false;
            }
            ++i;
            push(PK::String, start);
            continue;
        }
        if (c == '\'') {
            ++i;
            while (i < s.size() && s[i] != '\'' && s[i] != '\n') i += s[i] == '\\' ? 2 : 1;
            if (i >= s.size() || s[i] != '\'') {
                why = "a character literal has no end";
                return false;
            }
            ++i;
            push(PK::String, start);
            continue;
        }
        if (c == '$' && at(i + 1) == '"') {  // Lexer::InterpString: quotes inside a {hole} belong to the hole
            i += 2;
            int hole = 0;
            while (i < s.size() && (hole > 0 || s[i] != '"')) {
                if (s[i] == '\n' && hole > 0) break;
                if (hole > 0 && s[i] == '"') {
                    ++i;
                    while (i < s.size() && s[i] != '"' && s[i] != '\n') i += s[i] == '\\' ? 2 : 1;
                    ++i;
                    continue;
                }
                if (s[i] == '{') {
                    if (hole == 0 && at(i + 1) == '{') {
                        i += 2;
                        continue;
                    }
                    ++hole;
                } else if (s[i] == '}' && hole > 0) {
                    --hole;
                }
                i += s[i] == '\\' ? 2 : 1;
            }
            if (i >= s.size() || s[i] != '"') {
                why = "an interpolated string has no end";
                return false;
            }
            ++i;
            push(PK::String, start);
            continue;
        }
        if (c == '@' && at(i + 1) == '"') {  // @"verbatim": "" is a quote
            i += 2;
            for (;;) {
                if (i >= s.size()) {
                    why = "a verbatim string has no end";
                    return false;
                }
                if (s[i] == '"') {
                    if (at(i + 1) == '"') {
                        i += 2;
                        continue;
                    }
                    ++i;
                    break;
                }
                ++i;
            }
            push(PK::String, start);
            continue;
        }
        bool found = false;
        for (const char* op : kOps) {
            const std::size_t n = std::strlen(op);
            if (s.compare(i, n, op) == 0) {
                i += n;
                found = true;
                break;
            }
        }
        if (!found) {
            why = std::string("an unexpected character '") + c + "'";
            return false;
        }
        push(PK::Punct, start);
    }
    return true;
}

// ---- Spacing

bool In(const std::string& t, std::initializer_list<const char*> set) {
    for (const char* s : set)
        if (t == s) return true;
    return false;
}

// Words after which a `(` or an operator starts something new (not a call, not a binary operator).
bool KeywordWord(const std::string& w) {
    // the reserved words, and the few others that come before a value (`case -1:`, `yield -x`, `a and -b`); a word that
    // is often a variable's name (`from`, `with`, `until`) is not here, so `from + j` stays a sum
    return In(w, {"if", "while", "for", "foreach", "switch", "match", "catch", "return", "in", "throw", "and", "or",
                  "not", "is", "else", "case", "when", "yield", "await", "var", "own", "ref", "async", "spawn"});
}

// A piece after which `+ - * &` is a binary operator.
bool EndsValue(const Piece& p) {
    if (p.condClose) return false;  // `if (x < 0) -x else x`: the `-` starts the value
    if (p.kind == PK::Number || p.kind == PK::String) return true;
    if (p.kind == PK::Word) return !KeywordWord(p.text);
    return p.kind == PK::Punct && In(p.text, {")", "]"});
}

bool Binary(const std::string& t) {
    return In(t, {"=", "==", "!=", "&&", "||", "+=", "-=", "*=", "/=", "%=", "??", "?\?=", "=>", "->", "|", "^", "/",
                  "%", "+%", "-%", "*%", "+%=", "-%=", "*%="});
}
bool MaybeUnary(const std::string& t) { return In(t, {"+", "-", "*", "&"}); }
// Written spacing kept (see Format.hpp).
bool Kept(const std::string& t) {
    return In(t, {"<", ">", "<=", ">=", ".", "..", "..=", "...", "?", ":", "?.", "++", "--", "@", "~"});
}

std::string Written(const Piece& b) { return b.gap.empty() ? "" : " "; }

// The spaces between piece a and piece b on one line.
std::string Space(const Piece& a, const Piece& b) {
    if (b.kind == PK::LineComment) return b.gap.empty() ? " " : b.gap;
    if (a.kind == PK::BlockComment || b.kind == PK::BlockComment) return Written(b);
    const bool ap = a.kind == PK::Punct, bp = b.kind == PK::Punct;
    if ((ap && Kept(a.text)) || (bp && Kept(b.text))) return Written(b);
    if (ap && bp && a.text == ";" && b.text == ";") return Written(b);  // `for (int i = 0; ; i++)`, `for (;;)`
    if (bp && In(b.text, {")", "]", ",", ";"})) return "";
    if (ap && In(a.text, {"(", "["})) return "";
    if (ap && In(a.text, {",", ";"})) return " ";
    if (ap && a.text == "!") return "";
    if (ap && MaybeUnary(a.text) && a.unary) return a.lineStart ? Written(b) : "";
    if (bp && b.text == "(") {
        if (a.condClose) return " ";  // `if (c) (x >> 1) ^ m else x`: the value starts, it is not a call
        if (a.kind == PK::Word) return KeywordWord(a.text) ? " " : "";
        if (ap && In(a.text, {")", "]"})) return "";
    }
    if (bp && b.text == "[" && EndsValue(a)) return "";
    if (bp && b.text == "{") return " ";
    if (ap && a.text == "{") return bp && b.text == "}" ? "" : " ";
    if (bp && b.text == "}") return " ";
    if ((bp && (Binary(b.text) || (MaybeUnary(b.text) && !b.unary))) ||
        (ap && (Binary(a.text) || (MaybeUnary(a.text) && !a.unary))))
        return " ";
    return Written(b);
}

std::string Indent(int level) { return std::string(static_cast<std::size_t>(std::max(0, level)) * 4, ' '); }

bool Opener(const Piece& p) { return p.kind == PK::Punct && In(p.text, {"(", "[", "{"}); }
bool Closer(const Piece& p) { return p.kind == PK::Punct && In(p.text, {")", "]", "}"}); }
bool Code(const Piece& p) { return p.kind != PK::LineComment && p.kind != PK::BlockComment; }

// A line continues the expression of the line before (one more step of indent).
bool EndsOpen(const Piece& last) {
    return last.kind == PK::Punct && (Binary(last.text) || MaybeUnary(last.text) ||
                                      In(last.text, {"?", ".", "?.", "<=", ">=", "!"}));
}
bool StartsOpen(const Piece& first) {
    if (first.kind != PK::Punct) return false;
    if (MaybeUnary(first.text) || first.text == "!") return false;  // `*p = 1`, `-x` start a statement of their own
    return Binary(first.text) || In(first.text, {".", "?.", "?", ":", "<=", ">=", "&&", "||"});
}

struct Open {
    int inner;      // the indent of the lines inside
    int lineLevel;  // the indent of the line it was opened on (a line starting with its closer goes back there)
    bool isSwitch;  // a `switch` statement's `{`: its `case` and `default` lines go one step left
    bool paren;     // `(` or `[`: a line inside indented further than the layout's step keeps that (aligned arguments)
};

// A token, compared: kind, text, value, whether it shares a line with the one before, whether it touches the next one
// (for the one-character operators whose touching means something: `<<`, `..`, `+%`, `@name`).
struct TokKey {
    int type;
    std::string text;
    double number;
    bool suffix, isLong, sameLine, touches;
};

std::vector<TokKey> Keys(const std::vector<Token>& toks) {
    std::vector<TokKey> out;
    for (std::size_t i = 0; i < toks.size(); ++i) {
        const Token& t = toks[i];
        TokKey k{static_cast<int>(t.type), t.text, t.number, t.suffix, t.isLong, i > 0 && toks[i - 1].line == t.line, false};
        // the pairs the parser joins when they touch: `<<` `>>` `..` `.5` `+%` `-%` `*%` (and `%=`) `@name`
        if (i + 1 < toks.size()) {
            const Tok n = toks[i + 1].type;
            const bool pair = (t.type == Tok::Lt && n == Tok::Lt) || (t.type == Tok::Gt && n == Tok::Gt) ||
                              (t.type == Tok::Dot && (n == Tok::Dot || n == Tok::Number)) ||
                              ((t.type == Tok::Plus || t.type == Tok::Minus || t.type == Tok::Star) &&
                               (n == Tok::Percent || n == Tok::PercentEq)) ||
                              (t.type == Tok::At && n == Tok::Ident);
            if (pair) k.touches = toks[i + 1].line == t.line && toks[i + 1].column == t.column + 1;
        }
        out.push_back(std::move(k));
    }
    return out;
}

bool SameMeaning(const std::string& before, const std::string& after, std::string& why) {
    std::vector<Token> a, b;
    try {
        a = LexModule(before);
    } catch (const CompileError& e) {
        why = std::string("the lexer refuses the file (") + e.what() + ")";
        return false;
    }
    try {
        b = LexModule(after);
    } catch (const CompileError& e) {
        why = std::string("the formatted text does not lex (") + e.what() + "); a mistake of the formatter";
        return false;
    }
    std::vector<TokKey> ka = Keys(a), kb = Keys(b);
    for (std::size_t i = 0; i < std::min(ka.size(), kb.size()); ++i) {
        const TokKey &x = ka[i], &y = kb[i];
        if (x.type != y.type || x.text != y.text || std::memcmp(&x.number, &y.number, sizeof(double)) != 0 ||
            x.suffix != y.suffix || x.isLong != y.isLong || x.sameLine != y.sameLine || x.touches != y.touches) {
            why = "formatting would change the tokens at line " + std::to_string(a[i].line) +
                  "; a mistake of the formatter, the file is left as it is";
            return false;
        }
    }
    if (ka.size() != kb.size()) {
        why = "formatting would change the number of tokens; a mistake of the formatter, the file is left as it is";
        return false;
    }
    return true;
}

}  // namespace

FormatResult FormatSource(const std::string& source) {
    FormatResult r;
    r.text = source;
    std::vector<Piece> ps;
    if (!Scan(source, ps, r.why)) return r;
    // the `)` of a control statement's condition (`if (c) -1 else 1`: what follows it is a new value)
    {
        std::vector<bool> parens;  // per open `(`: does it follow a control keyword
        const Piece *prev = nullptr, *before = nullptr;
        for (Piece& p : ps) {
            if (!Code(p)) continue;
            if (p.kind == PK::Punct && p.text == "(") {
                // a `while` in the middle of a line ends a `do` (`} while (n != 0)`, `do m += 7 while (m < 20)`),
                // unless it follows `{`, `;`, `else` or another statement's condition
                const bool doWhile = prev && prev->kind == PK::Word && prev->text == "while" && prev->newlines == 0 &&
                                     before && !before->condClose && !In(before->text, {"{", ";", "else"});
                parens.push_back(!doWhile && prev && prev->kind == PK::Word &&
                                 In(prev->text, {"if", "while", "for", "foreach", "switch", "match", "catch", "when", "elif"}));
            } else if (p.kind == PK::Punct && p.text == ")" && !parens.empty()) {
                p.condClose = parens.back();
                parens.pop_back();
            }
            before = prev;
            prev = &p;
        }
    }
    // `for i in a..b` written without braces, its body on the next line: mark the head's last piece, so that line is
    // indented as the body of `for (...)` is. The head is one expression: on its line, a value-ending piece followed by
    // a word, number or text with no operator between means the body began there (`for i in 0..n s += 1`).
    {
        std::vector<std::size_t> code;
        for (std::size_t k = 0; k < ps.size(); ++k)
            if (Code(ps[k])) code.push_back(k);
        for (std::size_t c = 0; c + 2 < code.size(); ++c) {
            const Piece& f = ps[code[c]];
            if (!(f.kind == PK::Word && f.text == "for" && ps[code[c + 1]].kind == PK::Word &&
                  ps[code[c + 2]].kind == PK::Word && ps[code[c + 2]].text == "in" && ps[code[c + 1]].newlines == 0))
                continue;
            int depth = 0;
            std::size_t last = code[c + 2];
            bool bodyHere = false;
            for (std::size_t d = c + 3; d < code.size(); ++d) {
                const Piece& p = ps[code[d]];
                if (p.newlines > 0 && depth == 0) break;
                if (depth == 0 && p.kind == PK::Punct && p.text == "{") {
                    bodyHere = true;
                    break;
                }
                if (depth == 0 && d > c + 3 && EndsValue(ps[last]) &&
                    (p.kind == PK::Number || p.kind == PK::String || (p.kind == PK::Word && !KeywordWord(p.text)))) {
                    bodyHere = true;
                    break;
                }
                if (p.kind == PK::Punct && (p.text == "(" || p.text == "[")) ++depth;
                if (p.kind == PK::Punct && (p.text == ")" || p.text == "]") && depth > 0) --depth;
                last = code[d];
            }
            if (!bodyHere && last != code[c + 2]) ps[last].headEnd = true;
        }
    }
    // prefix or binary: `+ - * &` after something that ends a value is binary
    for (std::size_t i = 0; i < ps.size(); ++i)
        if (ps[i].kind == PK::Punct && MaybeUnary(ps[i].text)) {
            std::size_t k = i;
            while (k > 0 && !Code(ps[k - 1]) && ps[k].newlines == 0) --k;  // skip a /* */ before it on the line
            ps[i].lineStart = k == 0 || ps[k].newlines > 0;
            ps[i].unary = ps[i].lineStart || !EndsValue(ps[k - 1]);
        }

    std::string out;
    std::vector<Open> stack;
    const Piece* lastCode = nullptr;  // the last code piece written
    std::size_t i = 0;
    bool firstLine = true;
    while (i < ps.size()) {
        // one output line: pieces i..j-1 (a multi-line piece ends its own line's text but more may follow it)
        std::size_t j = i + 1;
        while (j < ps.size() && ps[j].newlines == 0) ++j;
        const Piece& first = ps[i];
        // blank lines
        int blanks = firstLine ? 0 : std::min(1, first.newlines - 1);
        if (Closer(first) && first.text == "}") blanks = 0;
        if (lastCode && lastCode->kind == PK::Punct && lastCode->text == "{") blanks = 0;
        for (int b = 0; b < blanks; ++b) out += "\n";
        // indent
        int level = stack.empty() ? 0 : stack.back().inner;
        if (Closer(first) && !stack.empty()) {
            level = stack.back().lineLevel;
        } else if (Code(first)) {
            if (!stack.empty() && stack.back().isSwitch && first.kind == PK::Word &&
                (first.text == "case" || first.text == "default"))
                level -= 1;
            else if (((lastCode && EndsOpen(*lastCode)) || StartsOpen(first)) && (stack.empty() || !stack.back().paren))
                level += 1;  // inside `( )` or `[ ]` the bracket's own step is the continuation
            else if (lastCode && (lastCode->condClose || lastCode->headEnd ||
                                  (lastCode->kind == PK::Word && lastCode->text == "else")) &&
                     !(first.kind == PK::Punct && first.text == "{"))
                level += 1;  // the body of `if (...)`, `for (...)` or `else` without braces, on the next line
        } else if (lastCode && EndsOpen(*lastCode) && (stack.empty() || !stack.back().paren)) {
            level += 1;
        }
        const int lineLevel = level;
        std::string line = Indent(level);
        if (Code(first) && !Closer(first) && !stack.empty() && stack.back().paren &&
            first.gap.find_first_not_of(' ') == std::string::npos && first.gap.size() > line.size())
            line = first.gap;  // arguments aligned under the line above stay aligned
        bool lineIsSwitch = first.kind == PK::Word && first.text == "switch";
        bool pushedThisLine = false;
        int base = lineLevel;  // a closer of a line opened earlier takes the base back to that line's indent
        for (std::size_t k = i; k < j; ++k) {
            const Piece& p = ps[k];
            if (k > i) line += Space(ps[k - 1], p);
            line += p.text;
            if (p.kind == PK::Word && p.text == "switch") lineIsSwitch = true;
            if (Opener(p)) {
                // several opened on one line count once: they all indent the lines inside by one step
                const int inner = pushedThisLine && !stack.empty() ? stack.back().inner : base + 1;
                stack.push_back(Open{inner, base, p.text == "{" && lineIsSwitch, p.text != "{"});
                pushedThisLine = true;
            } else if (Closer(p)) {
                if (!stack.empty()) {
                    base = std::min(base, stack.back().lineLevel);
                    stack.pop_back();
                }
                pushedThisLine = false;
            }
            if (Code(p)) lastCode = &p;
        }
        // no spaces at the end of a line (the last piece is never whitespace; a multi-line piece is kept as written)
        out += line;
        out += "\n";
        firstLine = false;
        i = j;
    }
    if (ps.empty()) out.clear();
    if (!SameMeaning(source, out, r.why)) {
        r.text = source;
        return r;
    }
    r.ok = true;
    r.text = out;
    return r;
}

// ---- The command

namespace {

bool ReadAll(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool IsFolder(const std::string& path) {
#ifdef _WIN32
    DWORD a = GetFileAttributesA(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

bool EndsWithOkay(const std::string& n) { return n.size() > 5 && n.compare(n.size() - 5, 5, ".okay") == 0; }

// Every .okay file under a folder, sorted; folders whose name starts with '.' are skipped.
void Collect(const std::string& dir, std::vector<std::string>& out) {
    std::vector<std::string> names;
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do names.push_back(fd.cFileName);
    while (FindNextFileA(h, &fd));
    FindClose(h);
    const char sep = '\\';
#else
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    while (dirent* e = readdir(d)) names.push_back(e->d_name);
    closedir(d);
    const char sep = '/';
#endif
    std::sort(names.begin(), names.end());
    for (const std::string& n : names) {
        if (n.empty() || n[0] == '.') continue;
        std::string path = dir + (dir.empty() || dir.back() == '/' || dir.back() == '\\' ? "" : std::string(1, sep)) + n;
        if (IsFolder(path)) Collect(path, out);
        else if (EndsWithOkay(n)) out.push_back(path);
    }
}

}  // namespace

int FormatCommand(int argc, char** argv) {
    bool check = false;
    std::vector<std::string> inputs;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--check") check = true;
        else if (a == "--help" || a == "-h") {
            std::cout << "usage: okayscript fmt [--check] <file.okay | folder>...\n"
                         "  formats each file in place (a folder: every .okay file under it)\n"
                         "  --check   change nothing; list the files that are not formatted (exit 1 when there is one)\n";
            return 0;
        } else if (!a.empty() && a[0] == '-') {
            std::cerr << "okayscript: unknown option " << a << " (okayscript fmt --help)\n";
            return 64;
        } else inputs.push_back(a);
    }
    if (inputs.empty()) {
        std::cerr << "okayscript: fmt needs a file or a folder (okayscript fmt --help)\n";
        return 64;
    }
    std::vector<std::string> files;
    for (const std::string& in : inputs) {
        if (IsFolder(in)) Collect(in, files);
        else files.push_back(in);
    }
    int rc = 0, changed = 0, refused = 0;
    for (const std::string& f : files) {
        std::string text;
        if (!ReadAll(f, text)) {
            std::cerr << "okayscript: can't read " << f << "\n";
            rc = 66;
            continue;
        }
        FormatResult r = FormatSource(text);
        if (!r.ok) {
            std::cerr << f << ": not formatted: " << r.why << "\n";
            ++refused;
            continue;
        }
        if (r.text == text) continue;
        ++changed;
        if (check) {
            std::cout << f << "\n";
            continue;
        }
        std::ofstream o(f, std::ios::binary);
        o << r.text;
        o.close();
        if (!o) {
            std::cerr << "okayscript: can't write " << f << "\n";
            rc = 73;
        } else {
            std::cout << "formatted " << f << "\n";
        }
    }
    if (rc != 0) return rc;
    if (refused > 0) return 2;
    if (check && changed > 0) {
        std::cerr << changed << " file(s) not formatted (okayscript fmt to format them)\n";
        return 1;
    }
    return 0;
}

}  // namespace native
}  // namespace okayscript
