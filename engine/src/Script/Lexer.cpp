#include "ScriptInternal.hpp"
#include <cctype>

namespace okay::script {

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

// $"..." can hold $"..." in its { }, each lexed by a nested Lex: cap how deep.
constexpr int kMaxInterpNesting = 16;
constexpr std::size_t npos = std::string::npos;

// Index just past the string literal ("..." or $"...") starting at src[j], or
// npos if it doesn't close on this line or nests deeper than allowed.
std::size_t SkipString(const std::string& src, std::size_t j, int depth, bool& tooDeep) {
    if (depth > kMaxInterpNesting) { tooDeep = true; return npos; }
    const bool interp = src[j] == '$';
    j += interp ? 2 : 1;
    while (j < src.size() && src[j] != '\n') {
        const char c = src[j];
        if (c == '\\') { j += 2; continue; }
        if (c == '"') return j + 1;
        if (interp && c == '{' && j + 1 < src.size() && src[j + 1] == '{') { j += 2; continue; }
        if (interp && c == '{') {
            int braces = 0;
            for (++j; j < src.size() && src[j] != '\n'; ) {
                if (src[j] == '"' || (src[j] == '$' && j + 1 < src.size() && src[j + 1] == '"')) {
                    j = SkipString(src, j, depth + 1, tooDeep);
                    if (j == npos) return npos;
                    continue;
                }
                if (src[j] == '{') ++braces;
                else if (src[j] == '}' && braces-- == 0) break;
                ++j;
            }
            if (j >= src.size() || src[j] != '}') return npos;
        }
        ++j;
    }
    return npos;
}

std::vector<Token> LexAt(const std::string& src, std::vector<ScriptDiagnostic>& diags, int depth, bool csharp);
} // namespace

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

std::vector<Token> Lex(const std::string& src, std::vector<ScriptDiagnostic>& diags, bool csharp) { return LexAt(src, diags, 0, csharp); }

namespace {
std::vector<Token> LexAt(const std::string& src, std::vector<ScriptDiagnostic>& diags, int depth, bool csharp) {
    std::vector<Token> out;
    std::size_t i = 0;
    int line = 1, col = 1;
    bool lineStart = true;   // only spaces so far on this line (C#'s # lines start one)
    auto peek = [&](std::size_t o = 0) -> char { return i + o < src.size() ? src[i + o] : '\0'; };
    auto adv = [&]() -> char {
        char c = src[i++];
        if (c == '\n') { ++line; col = 1; } else ++col;
        return c;
    };
    auto err = [&](SrcLoc l, const std::string& m) { diags.push_back({l.line, m, 0, l.col}); };
    while (i < src.size()) {
        char c = peek();
        if (c == '\n') lineStart = true;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { adv(); continue; }
        const bool atLineStart = lineStart;
        lineStart = false;
        // C# (ECMA-334 6.5, pre-processing directives): #region / #endregion / #pragma only name or tune
        // parts of the file, so the line is skipped; the conditional ones (#if, #define...) are not supported yet.
        if (csharp && c == '#' && atLineStart) {
            SrcLoc at{line, col};
            std::string dir;
            adv();
            while (std::isalpha((unsigned char)peek())) dir += adv();
            if (dir != "region" && dir != "endregion" && dir != "pragma" && dir != "nullable")
                err(at, "C# feature '#" + dir + "' isn't supported yet (only #region, #endregion and #pragma lines are)");
            while (i < src.size() && peek() != '\n') adv();
            continue;
        }
        // C#: 'c' is a char (ECMA-334 6.4.5.5): one letter, or an escape (\n \t \r \0 \\ \' \").
        if (csharp && c == '\'') {
            Token t;
            t.loc = {line, col};
            adv();
            std::string ch;
            bool closed = false, bad = false;
            while (i < src.size() && peek() != '\n') {
                const char d = adv();
                if (d == '\'') { closed = true; break; }
                if (d == '\\' && i < src.size() && peek() != '\n') {
                    const char e = adv();
                    switch (e) {
                        case 'n': ch += '\n'; break; case 't': ch += '\t'; break; case 'r': ch += '\r'; break;
                        case '0': ch += std::string(1, '\0'); break; case '\\': ch += '\\'; break;
                        case '\'': ch += '\''; break; case '"': ch += '"'; break;
                        default: bad = true; break;
                    }
                    continue;
                }
                ch += d;
            }
            // one character: one byte, or one UTF-8 sequence (a lead byte and its continuation bytes)
            std::size_t len = 0;
            if (!ch.empty()) {
                const unsigned char b0 = (unsigned char)ch[0];
                len = b0 < 0x80 ? 1 : b0 >= 0xF0 ? 4 : b0 >= 0xE0 ? 3 : b0 >= 0xC0 ? 2 : 1;
            }
            if (!closed) err(t.loc, "This char is never closed: add a closing '");
            else if (bad) err(t.loc, "This char has an escape C# scripts don't know (use \\n, \\t, \\r, \\0, \\\\, \\' or \\\")");
            else if (ch.empty()) err(t.loc, "A char holds one letter: '' is empty");
            else if (ch.size() != len) err(t.loc, "A char holds one letter, like 'a': for text use double quotes, \"" + ch + "\"");
            t.type = T::CharLit;
            t.text = ch;
            out.push_back(std::move(t));
            continue;
        }
        // C#: @"verbatim text": no escapes, "" is one quote, may span lines.
        if (csharp && c == '@' && peek(1) == '"') {
            Token t;
            t.loc = {line, col};
            adv(); adv();
            bool closed = false;
            while (i < src.size()) {
                const char d = adv();
                if (d == '"') {
                    if (peek() == '"') { adv(); t.text += '"'; continue; }
                    closed = true;
                    break;
                }
                if (d != '\r') t.text += d;
            }
            if (!closed) err(t.loc, "This text is never closed: add a closing \"");
            t.type = T::StringLit;
            out.push_back(std::move(t));
            continue;
        }
        // C#: @name is the name itself (a keyword used as a name).
        if (csharp && c == '@' && (std::isalpha((unsigned char)peek(1)) || peek(1) == '_')) { adv(); continue; }
        if (c == '/' && peek(1) == '/') { while (i < src.size() && peek() != '\n') adv(); continue; }
        if (c == '/' && peek(1) == '*') {
            SrcLoc at{line, col};
            adv(); adv();
            while (i < src.size() && !(peek() == '*' && peek(1) == '/')) adv();
            if (i >= src.size()) { err(at, "This comment is never closed: add */"); break; }
            adv(); adv();
            continue;
        }
        Token t;
        t.loc = {line, col};
        if (std::isalpha((unsigned char)c) || c == '_') {
            while (std::isalnum((unsigned char)peek()) || peek() == '_') t.text += adv();
            auto k = Keywords().find(t.text);
            t.type = k != Keywords().end() ? k->second : T::Ident;
            out.push_back(std::move(t));
            continue;
        }
        if (std::isdigit((unsigned char)c) || (c == '.' && std::isdigit((unsigned char)peek(1)))) {
            bool isFloat = false;
            while (std::isdigit((unsigned char)peek())) t.text += adv();
            if (peek() == '.' && std::isdigit((unsigned char)peek(1))) {
                isFloat = true;
                t.text += adv();
                while (std::isdigit((unsigned char)peek())) t.text += adv();
            }
            if (peek() == 'f' || peek() == 'F') { adv(); isFloat = true; }   // 5f is a float, like 5.0
            else if (csharp && (peek() == 'd' || peek() == 'D' || peek() == 'm' || peek() == 'M')) { adv(); isFloat = true; }   // C#: double and decimal numbers are floats here
            else if (csharp && (peek() == 'L' || peek() == 'l' || peek() == 'u' || peek() == 'U')) {
                std::string rest;
                while (std::isalnum((unsigned char)peek())) rest += adv();
                err(t.loc, "C# feature 'long / unsigned numbers' isn't supported yet: '" + t.text + rest + "' must be an int (" + t.text + ")");
            }
            if (std::isalpha((unsigned char)peek()) || peek() == '_') {
                std::string rest;
                while (std::isalnum((unsigned char)peek()) || peek() == '_') rest += adv();
                err(t.loc, "'" + t.text + rest + "' isn't a number. Numbers are written like 5, 2.5 or 2.5f" +
                           std::string(csharp && (rest[0] == 'x' || rest[0] == 'X' || rest[0] == 'b' || rest[0] == 'B') && t.text == "0"
                                       ? " (C# feature 'hexadecimal and binary numbers' isn't supported yet)" : ""));
            }
            t.type = isFloat ? T::FloatLit : T::IntLit;
            out.push_back(std::move(t));
            continue;
        }
        // $"text {expr} {num:F2} {{braces}}": the literal parts are StringLit tokens,
        // each { } is lexed on its own and its tokens sit between InterpHole and
        // InterpHoleEnd, all inside InterpBegin ... InterpEnd.
        if (c == '$' && peek(1) == '"') {
            t.type = T::InterpBegin;
            t.text = "$\"";
            const SrcLoc begin = t.loc;
            out.push_back(std::move(t));
            adv(); adv();
            std::string lit;
            SrcLoc litLoc{line, col};
            auto flush = [&]() {
                if (lit.empty()) return;
                Token l; l.type = T::StringLit; l.text = std::move(lit); l.loc = litLoc;
                out.push_back(std::move(l));
                lit.clear();
            };
            bool closed = false, broken = false;
            while (i < src.size() && peek() != '\n') {
                const char d = peek();
                if (lit.empty()) litLoc = {line, col};
                if (d == '"') { adv(); closed = true; break; }
                if (d == '\\' && i + 1 < src.size() && peek(1) != '\n') {   // a \ at the end of the line escapes nothing
                    adv();
                    const char e = adv();
                    switch (e) {
                        case 'n': lit += '\n'; break; case 't': lit += '\t'; break;
                        case '"': lit += '"'; break; case '\\': lit += '\\'; break;
                        case 'r': if (csharp) { lit += '\r'; break; } [[fallthrough]];
                        case '\'': if (csharp) { lit += '\''; break; } [[fallthrough]];
                        default: err({line, col - 2}, std::string("'\\") + e + "' isn't an escape OkayScript knows (use \\n, \\t, \\\" or \\\\)");
                    }
                    continue;
                }
                if ((d == '{' || d == '}') && peek(1) == d) { lit += d; adv(); adv(); continue; }
                if (d == '}') { err({line, col}, "A } on its own in $\"...\" is written }}"); adv(); continue; }
                if (d != '{') { lit += adv(); continue; }
                // A hole: find its '}' and any top-level ':' (a format), skipping nested text and brackets.
                flush();
                const SrcLoc holeLoc{line, col};
                adv();
                const std::size_t start = i;
                const SrcLoc exprLoc{line, col};
                std::size_t j = i, colon = npos;
                int brackets = 0;
                bool ok = false, tooDeep = false;
                while (j < src.size() && src[j] != '\n') {
                    const char h = src[j];
                    if (h == '"' || (h == '$' && j + 1 < src.size() && src[j + 1] == '"')) {
                        j = SkipString(src, j, depth + 1, tooDeep);
                        if (j == npos) break;
                        continue;
                    }
                    if (h == '(' || h == '[' || h == '{') ++brackets;
                    else if (h == ')' || h == ']') --brackets;
                    else if (h == '}') { if (brackets == 0) { ok = true; break; } --brackets; }
                    else if (h == ':' && brackets == 0 && colon == npos) colon = j;
                    ++j;
                }
                if (!ok) {
                    err(holeLoc, tooDeep ? "This $\"...\" is nested too deeply" : "This { in $\"...\" is never closed");
                    while (i < src.size() && peek() != '\n') adv();
                    broken = true;
                    break;
                }
                const std::size_t exprEnd = colon != npos ? colon : j;
                const std::string expr = src.substr(start, exprEnd - start);
                if (expr.find_first_not_of(" \t") == npos) {
                    err(holeLoc, "Empty { } in $\"...\": put a value inside, like {score}");
                } else {
                    Token hb; hb.type = T::InterpHole; hb.text = "{"; hb.loc = holeLoc;
                    out.push_back(std::move(hb));
                    // The { } is on this line, so its tokens and errors only move right.
                    std::vector<ScriptDiagnostic> sub;
                    std::vector<Token> inner = LexAt(expr, sub, depth + 1, csharp);
                    inner.pop_back();   // its End
                    for (Token& k : inner) { k.loc.line = exprLoc.line; k.loc.col += exprLoc.col - 1; out.push_back(std::move(k)); }
                    for (ScriptDiagnostic& g : sub) { g.line = exprLoc.line; g.column += exprLoc.col - 1; diags.push_back(std::move(g)); }
                    if (colon != npos) {
                        Token f; f.type = T::InterpFormat; f.text = src.substr(colon + 1, j - colon - 1);
                        f.loc = {exprLoc.line, exprLoc.col + (int)(colon + 1 - start)};
                        out.push_back(std::move(f));
                    }
                }
                while (i < j) adv();
                Token he; he.type = T::InterpHoleEnd; he.text = "}"; he.loc = {line, col};
                adv();
                if (expr.find_first_not_of(" \t") != npos) out.push_back(std::move(he));
            }
            flush();
            if (!closed && !broken) err(begin, "This text is never closed: add a closing \"");
            Token e; e.type = T::InterpEnd; e.loc = {line, col};
            out.push_back(std::move(e));
            continue;
        }
        if (c == '"') {
            adv();
            bool closed = false;
            while (i < src.size()) {
                char d = adv();
                if (d == '"') { closed = true; break; }
                if (d == '\n') break;
                if (d == '\\' && i < src.size() && peek() != '\n') {   // a \ at the end of the line escapes nothing
                    char e = adv();
                    switch (e) {
                        case 'n': t.text += '\n'; break; case 't': t.text += '\t'; break;
                        case '"': t.text += '"'; break; case '\\': t.text += '\\'; break;
                        case 'r': if (csharp) { t.text += '\r'; break; } [[fallthrough]];
                        case '\'': if (csharp) { t.text += '\''; break; } [[fallthrough]];
                        default: err({line, col - 2}, std::string("'\\") + e + "' isn't an escape OkayScript knows (use \\n, \\t, \\\" or \\\\)");
                    }
                    continue;
                }
                t.text += d;
            }
            if (!closed) err(t.loc, "This text is never closed: add a closing \"");
            t.type = T::StringLit;
            out.push_back(std::move(t));
            continue;
        }
        auto two = [&](char a, char b) { return peek() == a && peek(1) == b; };
        struct Op { const char* s; T t; };
        static const Op ops[] = {
            {"++", T::PlusPlus}, {"--", T::MinusMinus}, {"+=", T::PlusEq}, {"-=", T::MinusEq}, {"*=", T::StarEq},
            {"/=", T::SlashEq}, {"%=", T::PercentEq}, {"==", T::EqEq}, {"!=", T::NotEq}, {"<=", T::Le},
            {">=", T::Ge}, {"&&", T::AndAnd}, {"||", T::OrOr}, {"=>", T::Arrow}};
        bool matched = false;
        if (peek() == '?' && peek(1) == '?') {   // ?? and ??=
            const bool eq = peek(2) == '=';
            adv(); adv(); if (eq) adv();
            t.type = eq ? T::QuestionQuestionEq : T::QuestionQuestion;
            t.text = eq ? "??=" : "??";
            matched = true;
        } else if (two('?', '.') && !std::isdigit((unsigned char)peek(2))) {   // a ? .5f : 1 stays a ternary
            adv(); adv();
            t.type = T::QuestionDot; t.text = "?.";
            matched = true;
        }
        if (!matched)
        for (const Op& o : ops)
            if (two(o.s[0], o.s[1])) { adv(); adv(); t.type = o.t; t.text = o.s; matched = true; break; }
        if (!matched) {
            switch (c) {
                case '(': t.type = T::LParen; break; case ')': t.type = T::RParen; break;
                case '{': t.type = T::LBrace; break; case '}': t.type = T::RBrace; break;
                case '[': t.type = T::LBracket; break; case ']': t.type = T::RBracket; break;
                case ',': t.type = T::Comma; break; case '.': t.type = T::Dot; break;
                case ';': t.type = T::Semicolon; break; case ':': t.type = T::Colon; break;
                case '?': t.type = T::Question; break;
                case '+': t.type = T::Plus; break; case '-': t.type = T::Minus; break;
                case '*': t.type = T::Star; break; case '/': t.type = T::Slash; break;
                case '%': t.type = T::Percent; break; case '!': t.type = T::Not; break;
                case '<': t.type = T::Lt; break; case '>': t.type = T::Gt; break;
                case '=': t.type = T::Assign; break;
                default:
                    if (csharp) err(t.loc, std::string("C# feature '") + c + "' (bit operators, pointers, ~, ^) isn't supported yet");
                    else err(t.loc, std::string("'") + c + "' isn't used in OkayScript");
                    adv();
                    continue;
            }
            t.text = std::string(1, adv());
        }
        out.push_back(std::move(t));
    }
    Token end; end.type = T::End; end.loc = {line, col};
    out.push_back(end);
    return out;
}
} // namespace

} // namespace okay::script
