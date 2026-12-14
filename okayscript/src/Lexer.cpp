// The OkayScript lexer. Moved unchanged from engine/src/Scripting/OkayScriptVMInternal.hpp (written for this
// project; no other project's code). Only the class split into Lexer.hpp (declarations) and this file changed.
// 2026-12-05: the one lexer of all three front ends. The engine front end's dialect (LexOptions::engine; it was
// engine/src/Script/Lexer.cpp, also written for this project) moved in here; the cursor, comments, names, escapes,
// verbatim strings and operators are shared, the rest is in the "engine dialect" part at the end.
#include "okayscript/Lexer.hpp"
#include "okayscript/detail/Text.hpp"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace okayscript {

const char* TokName(Tok t) {
    switch (t) {
        case Tok::End: return "end of file"; case Tok::Number: return "number"; case Tok::String: return "string";
        case Tok::InterpString: return "interpolated string"; case Tok::Ident: return "identifier";
        case Tok::Var: return "'var'"; case Tok::If: return "'if'"; case Tok::Else: return "'else'";
        case Tok::While: return "'while'"; case Tok::For: return "'for'"; case Tok::In: return "'in'";
        case Tok::Function: return "'function'"; case Tok::Return: return "'return'"; case Tok::True: return "'true'";
        case Tok::False: return "'false'"; case Tok::Break: return "'break'"; case Tok::Continue: return "'continue'";
        case Tok::Question: return "'?'"; case Tok::Colon: return "':'"; case Tok::QuestionQuestion: return "'?\?'";
        case Tok::QuestionQuestionEq: return "'?\?='"; case Tok::QuestionDot: return "'?.'";
        case Tok::Plus: return "'+'"; case Tok::Minus: return "'-'"; case Tok::Star: return "'*'";
        case Tok::Slash: return "'/'"; case Tok::Percent: return "'%'"; case Tok::Assign: return "'='";
        case Tok::PlusEq: return "'+='"; case Tok::MinusEq: return "'-='"; case Tok::StarEq: return "'*='";
        case Tok::SlashEq: return "'/='"; case Tok::Inc: return "'++'"; case Tok::Dec: return "'--'";
        case Tok::Eq: return "'=='"; case Tok::Ne: return "'!='"; case Tok::Lt: return "'<'"; case Tok::Gt: return "'>'";
        case Tok::Le: return "'<='"; case Tok::Ge: return "'>='"; case Tok::Not: return "'!'"; case Tok::And: return "'&&'";
        case Tok::Or: return "'||'"; case Tok::LParen: return "'('"; case Tok::RParen: return "')'";
        case Tok::LBrace: return "'{'"; case Tok::RBrace: return "'}'"; case Tok::LBracket: return "'['";
        case Tok::RBracket: return "']'"; case Tok::Comma: return "','"; case Tok::Semicolon: return "';'";
        case Tok::Dot: return "'.'"; case Tok::PercentEq: return "'%='"; case Tok::BitAnd: return "'&'";
        case Tok::BitOr: return "'|'"; case Tok::BitXor: return "'^'"; case Tok::Arrow: return "'=>'";
        case Tok::BitNot: return "'~'"; case Tok::Shl: return "'<<'"; case Tok::Shr: return "'>>'"; case Tok::Is: return "'is'";
        case Tok::ResultArrow: return "'->'"; case Tok::At: return "'@'";
        case Tok::Char: return "char"; case Tok::InterpBegin: return "$\"";
        case Tok::InterpHole: return "'{'"; case Tok::InterpFormat: return "format";
        case Tok::InterpHoleEnd: return "'}'"; case Tok::InterpEnd: return "end of interpolated string";
    }
    return "token";
}


std::vector<Token> Lexer::Scan() {
    if (m_opt.engine) return ScanEngine();
    std::vector<Token> out;
    while (!AtEnd()) {
        SkipTrivia();
        if (AtEnd()) break;
        const int line = m_line, col = m_col;
        char c = Peek();
        // a '.' starts a number before a digit (.5), but not as a range's second dot (`i..3` is i, '.', '.', 3)
        const bool dotNumber = c == '.' && std::isdigit((unsigned char)Peek(1)) && !(m_pos > 0 && m_src[m_pos - 1] == '.');
        Token t = (std::isdigit((unsigned char)c) || dotNumber) ? Number()
                : (std::isalpha((unsigned char)c) || c == '_') ? Ident()
                : (c == '"' && Peek(1) == '"' && Peek(2) == '"') ? TripleString(false)
                : c == '"' ? String()
                : c == '\'' ? CharLiteral()
                : (c == '$' && Peek(1) == '"' && Peek(2) == '"' && Peek(3) == '"') ? TripleString(true)
                : (c == '$' && Peek(1) == '"') ? InterpString()
                : (c == '@' && Peek(1) == '"') ? VerbatimString()
                : Operator();
        t.line = line;
        t.column = col;
        out.push_back(std::move(t));
    }
    Token end{Tok::End, "", 0, m_line};
    end.column = m_col;
    out.push_back(std::move(end));
    return out;
}

bool Lexer::SkipBlockComment() {
    Advance(); Advance();
    while (!AtEnd() && !(Peek() == '*' && Peek(1) == '/')) Advance();
    if (AtEnd()) return false;
    Advance(); Advance();
    return true;
}

std::string Lexer::Word() {
    std::string s;
    while (std::isalnum((unsigned char)Peek()) || Peek() == '_') s += Advance();
    return s;
}

bool Lexer::SimpleEscape(char e, std::string& out) const {
    switch (e) {
        case 'n': out += '\n'; return true;
        case 't': out += '\t'; return true;
        case '"': out += '"'; return true;
        case '\\': out += '\\'; return true;
        case 'r': if (m_opt.csharp) { out += '\r'; return true; } return false;
        case '\'': if (m_opt.csharp) { out += '\''; return true; } return false;
        default: return false;
    }
}

std::string ReadEscape(const std::string& s, std::size_t& i, std::uint32_t& cp, const char* what, bool* rawByte) {
    const std::size_t start = i;
    if (rawByte) *rawByte = false;
    ++i;
    if (i >= s.size()) return std::string("unterminated ") + what;
    const char c = s[i++];
    switch (c) {
        case 'n': cp = 10; return "";
        case 't': cp = 9; return "";
        case 'r': cp = 13; return "";
        case '0': cp = 0; return "";
        case '\\': cp = '\\'; return "";
        case '"': cp = '"'; return "";
        case '\'': cp = '\''; return "";
        case 'u': break;
        case 'x': {
            // \xHH: exactly two hex digits, one byte (design note 112). 00 to 7F are the ASCII characters; 80 to FF,
            // where rawByte is given (a string), set *rawByte and go in the text as that one byte, not as a UTF-8
            // sequence; where it is not (a character literal, which holds one Unicode character) they are refused.
            auto hex = [](char d) { return d <= '9' ? d - '0' : (d | 0x20) - 'a' + 10; };
            if (i + 1 >= s.size() || !std::isxdigit((unsigned char)s[i]) || !std::isxdigit((unsigned char)s[i + 1]))
                return "`\\x` needs two hex digits, as in \\x41";
            cp = (std::uint32_t)(hex(s[i]) * 16 + hex(s[i + 1]));
            i += 2;
            if (cp < 0x80) return "";
            if (!rawByte) {
                static const char kDigits[] = "0123456789ABCDEF";
                const std::string u{kDigits[cp >> 4], kDigits[cp & 15]};
                return "`" + s.substr(start, i - start) + "` is above \\x7F: a " + what +
                       " holds one Unicode character, which is written \\u{" + u + "}";
            }
            *rawByte = true;
            return "";
        }
        default: return std::string("unknown escape `\\") + c + "` in a " + what;
    }
    // \u{1F600}: one to six hex digits, a code point that is a character (not a surrogate, at most 10FFFF)
    const char* const needs = "`\\u` needs {hex digits}, as in \\u{1F600}";
    if (i >= s.size() || s[i] != '{') return needs;
    ++i;
    std::uint64_t v = 0;
    int digits = 0;
    while (i < s.size() && std::isxdigit((unsigned char)s[i]) && digits <= 8) {
        const char d = s[i++];
        v = v * 16 + (std::uint64_t)(std::isdigit((unsigned char)d) ? d - '0' : (std::tolower((unsigned char)d) - 'a' + 10));
        ++digits;
    }
    if (i >= s.size() || s[i] != '}' || digits == 0) return needs;
    ++i;
    if (v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return "`" + s.substr(start, i - start) + "` is not a valid character";
    cp = (std::uint32_t)v;
    return "";
}

void Lexer::AdvanceTo(std::size_t to) {
    while (m_pos < to && !AtEnd()) Advance();
}

void Lexer::ScriptEscape(std::string& out, int line, int col, bool interp) {
    std::size_t j = m_pos - 1;   // the backslash (just read)
    std::uint32_t cp = 0;
    bool raw = false;   // \x80 to \xFF: one byte, not a code point
    const std::string err = ReadEscape(m_src, j, cp, "string", &raw);
    if (!err.empty()) {
        if (interp && (Peek() == '{' || Peek() == '}'))
            throw ScriptError("write `{{` or `}}` for a brace in an interpolated string, not a backslash", line, col);
        throw ScriptError(err, line, col);
    }
    AdvanceTo(j);
    if (interp && (cp == '{' || cp == '}')) out += (char)cp;   // doubled: the template's {{ / }}
    if (raw) out += (char)cp;
    else out += detail::Utf8Encode(cp);
}

bool Lexer::AtEnd() const { return m_pos >= m_src.size(); }
char Lexer::Peek(int o) const { return (m_pos + o < m_src.size()) ? m_src[m_pos + o] : '\0'; }
char Lexer::Advance() {
    char c = m_src[m_pos++];
    if (c == '\n') { ++m_line; m_col = 1; }
    else if (c != '\r' || m_opt.engine) ++m_col;   // the engine dialect counts '\r' as a column, as it always did
    return c;
}

void Lexer::SkipTrivia() {
    while (!AtEnd()) {
        char c = Peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { Advance(); }
        else if (c == '/' && Peek(1) == '/') { while (!AtEnd() && Peek() != '\n') Advance(); }
        else if (c == '/' && Peek(1) == '*') SkipBlockComment();   // C#-style /* block comment */ (unclosed: to the end)
        else if (c == '#') { while (!AtEnd() && Peek() != '\n') Advance(); }
        else break;
    }
}

// The one reading of number literals for the script VM and the native compiler (LANGUAGE_COMPLETENESS U-2): decimal
// (42, 2.5, .5), with an exponent (1e3, 1.5e-7), hex (0xFF) and binary (0b101) whole numbers; the C# suffixes f, d and
// L are read (the native compiler refuses them, OS2011). A malformed number is an error here, at the number: two
// '.' (1.2.3), a digit not of the base (0x1G), a letter or '_' glued on (12abc), a hex or binary number past 64 bits,
// a value too large for a double. A '.' followed by '.' ends the number: `0..3` is 0, '.', '.', 3 (a range). A number
// that starts with '.' right after a value is a tuple's item (`t.0.1`): it is read as written, for the parser.
Token Lexer::Number() {
    const int sl = m_line, sc = m_col;
    auto glued = [&](const std::string& s) {
        std::string w = s;
        while (std::isalnum((unsigned char)Peek()) || Peek() == '_') w += Advance();
        return w;
    };
    if (Peek() == '0' && (Peek(1) == 'x' || Peek(1) == 'X' || Peek(1) == 'b' || Peek(1) == 'B') &&
        (std::isalnum((unsigned char)Peek(2)) || Peek(2) == '_')) {
        // 0x9E3779B1, 0b1010: a whole number of at most 64 bits; its token text is its decimal digits
        std::string spelled;
        spelled += Advance();
        spelled += Advance();
        const unsigned base = (spelled[1] == 'x' || spelled[1] == 'X') ? 16 : 2;
        spelled = glued(spelled);
        std::uint64_t v = 0;
        for (std::size_t k = 2; k < spelled.size(); ++k) {
            const char c = spelled[k];
            const unsigned d = c >= '0' && c <= '9' ? (unsigned)(c - '0') : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10)
                             : c >= 'A' && c <= 'F' ? (unsigned)(c - 'A' + 10) : 99u;
            if (d >= base)
                throw ScriptError("`" + spelled + "` is not a number: '" + std::string(1, c) + "' is not a base-" +
                                  std::to_string(base) + " digit", sl, sc);
            if (v > (UINT64_MAX - d) / base) throw ScriptError("`" + spelled + "` does not fit in unsigned long", sl, sc);
            v = v * base + d;
        }
        Token t{Tok::Number, std::to_string(v), (double)v, m_line};
        return t;
    }
    std::string s;
    // digits and dots; a '.' before another '.' is a range's, not the number's
    while (std::isdigit((unsigned char)Peek()) || (Peek() == '.' && Peek(1) != '.')) s += Advance();
    // a '.' right after a name, a number, ')' or ']' starts a tuple's item (`t.0.1`, `f().1`), not a fraction
    const char before = m_pos > s.size() ? m_src[m_pos - s.size() - 1] : ' ';
    const bool tupleItem = s[0] == '.' && (std::isalnum((unsigned char)before) || before == '_' || before == ')' || before == ']');
    if (tupleItem) {   // `t.0.1` (round E6): the parser reads the items
        return Token{Tok::Number, s, std::strtod(s.c_str(), nullptr), m_line};
    }
    if (std::count(s.begin(), s.end(), '.') > 1)
        throw ScriptError("'" + s + "' is not a number (more than one '.')", sl, sc);
    // an exponent: e or E, an optional sign, at least one digit
    if ((Peek() == 'e' || Peek() == 'E') &&
        (std::isdigit((unsigned char)Peek(1)) || ((Peek(1) == '+' || Peek(1) == '-') && std::isdigit((unsigned char)Peek(2))))) {
        s += Advance();
        if (!std::isdigit((unsigned char)Peek())) s += Advance();
        while (std::isdigit((unsigned char)Peek())) s += Advance();
    }
    // Accept C# numeric suffixes (5f, 1.0f, 2d) so pasted code reads: the VM's migration notes say they do nothing, the
    // native compiler refuses them (OS2011).
    bool suffix = false, isLong = false;
    if (Peek() == 'f' || Peek() == 'F' || Peek() == 'd' || Peek() == 'D') { Advance(); suffix = true; }
    else if ((Peek() == 'L' || Peek() == 'l') && !std::isalnum((unsigned char)Peek(1)) && Peek(1) != '_') {
        // 123L: a 64-bit whole number (where the value type has them; else the same number as 123)
        if (s.find_first_of(".eE") != std::string::npos)
            throw ScriptError("a number with a fraction can't be a whole number (L)", m_line, m_col);
        Advance();
        isLong = true;
    }
    if (std::isalnum((unsigned char)Peek()) || Peek() == '_') {
        const std::string written = (suffix || isLong) ? m_src.substr(m_pos - s.size() - 1, s.size() + 1) : s;
        throw ScriptError("'" + glued(written) + "' is not a number", sl, sc);
    }
    // Too large for a double, or so small that nothing is left (C's ERANGE with infinity or 0): the lexer's error at
    // the number. A subnormal number (5e-324) is a number.
    errno = 0;
    const double value = std::strtod(s.c_str(), nullptr);
    if (errno == ERANGE && (std::isinf(value) || value == 0.0)) throw ScriptError("number out of range", sl, sc);
    Token t{Tok::Number, s, value, m_line};
    t.suffix = suffix;
    t.isLong = isLong;
    t.isFloat = s.find_first_of(".eE") != std::string::npos;
    return t;
}

Token Lexer::String() {
    const int sl = m_line, sc = m_col;
    Advance(); // opening quote
    std::string s;
    while (!AtEnd() && Peek() != '"') {
        const int el = m_line, ec = m_col;
        char c = Advance();
        if (c == '\\' && !AtEnd()) { ScriptEscape(s, el, ec, false); continue; }
        s += c;
    }
    if (AtEnd()) throw ScriptError("unterminated string", sl, sc);
    Advance(); // closing quote
    return {Tok::String, s, 0, m_line};
}

namespace {
// The UTF-8 sequence at s[i] (RFC 3629: no overlong forms, no surrogates, nothing above U+10FFFF); advances i.
bool DecodeUtf8At(const std::string& s, std::size_t& i, std::uint32_t& cp) {
    const unsigned char c = (unsigned char)s[i];
    const int n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (n == 0 || i + (std::size_t)n > s.size()) return false;
    std::uint32_t v = n == 1 ? c : n == 2 ? (c & 0x1F) : n == 3 ? (c & 0x0F) : (c & 0x07);
    for (int k = 1; k < n; ++k) {
        const unsigned char d = (unsigned char)s[i + (std::size_t)k];
        if ((d >> 6) != 2) return false;
        v = (v << 6) | (d & 0x3F);
    }
    static const std::uint32_t least[5] = {0, 0, 0x80, 0x800, 0x10000};
    if (v < least[n] || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return false;
    cp = v;
    i += (std::size_t)n;
    return true;
}
} // namespace

// A character literal: exactly one character, written as itself (UTF-8) or as an escape ('\n', '\u{1F600}'). A
// Tok::Char token: the code point in `number`, its UTF-8 bytes in `text`. Errors are at the opening quote.
Token Lexer::CharLiteral() {
    const int sl = m_line, sc = m_col;
    Advance();   // opening quote
    if (AtEnd() || Peek() == '\n') throw ScriptError("unterminated character literal", sl, sc);
    if (Peek() == '\'') throw ScriptError("an empty character literal", sl, sc);
    std::size_t j = m_pos;
    std::uint32_t cp = 0;
    if (Peek() == '\\') {
        const std::string err = ReadEscape(m_src, j, cp, "character literal");
        if (!err.empty()) throw ScriptError(err, sl, sc);
    } else if (!DecodeUtf8At(m_src, j, cp)) {
        throw ScriptError("this character is not valid UTF-8", sl, sc);
    }
    AdvanceTo(j);
    if (Peek() != '\'') {
        // 'ab': a closing quote later on the line; 'a with none
        while (!AtEnd() && Peek() != '\'' && Peek() != '\n') Advance();
        if (Peek() == '\'') throw ScriptError("a character literal holds exactly one character", sl, sc);
        throw ScriptError("unterminated character literal", sl, sc);
    }
    Advance();   // closing quote
    Token t{Tok::Char, detail::Utf8Encode(cp), (double)cp, m_line};
    return t;
}

std::vector<InterpPiece> SplitInterpolation(const std::string& tpl, bool rawEscapes) {
    std::vector<InterpPiece> out;
    InterpPiece lit;
    auto flush = [&]() {
        if (!lit.text.empty()) out.push_back(lit);
        lit = InterpPiece();
    };
    for (std::size_t i = 0; i < tpl.size(); ++i) {
        const char c = tpl[i];
        if (lit.text.empty()) lit.at = i;
        if (rawEscapes && c == '\\' && i + 1 < tpl.size()) {
            lit.text += c;
            lit.text += tpl[++i];
            if (tpl[i] == 'u' && i + 1 < tpl.size() && tpl[i + 1] == '{')  // \u{263A}: its braces are not a hole
                while (++i < tpl.size()) {
                    lit.text += tpl[i];
                    if (tpl[i] == '}') break;
                }
            continue;
        }
        if ((c == '{' || c == '}') && i + 1 < tpl.size() && tpl[i + 1] == c) {
            lit.text += c;
            ++i;
            continue;
        }
        if (c != '{') {
            lit.text += c;
            continue;
        }
        flush();
        InterpPiece hole;
        hole.hole = true;
        hole.at = i + 1;
        hole.closed = false;
        int depth = 1;
        char quote = 0;
        for (++i; i < tpl.size(); ++i) {
            const char h = tpl[i];
            if (quote) {
                if (h == '\\' && i + 1 < tpl.size()) {  // an escape: both bytes stay, the second one is not the quote
                    hole.text += h;
                    hole.text += tpl[++i];
                    continue;
                }
                if (h == quote) quote = 0;
            } else if (h == '"' || h == '\'') {
                quote = h;
            } else if (h == '{') {
                ++depth;
            } else if (h == '}' && --depth == 0) {
                hole.closed = true;
                break;
            }
            hole.text += h;
        }
        // the marks: after the first ':' outside brackets and quotes, unless a `?` comes first
        int nest = 0;
        char q = 0;
        for (std::size_t k = 0; k < hole.text.size(); ++k) {
            const char ch = hole.text[k];
            if (q) {
                if (ch == '\\') ++k;
                else if (ch == q) q = 0;
                continue;
            }
            if (ch == '"' || ch == '\'') q = ch;
            else if (ch == '(' || ch == '[' || ch == '{') ++nest;
            else if (ch == ')' || ch == ']' || ch == '}') --nest;
            else if (ch == '?' && nest == 0) break;
            else if (ch == ':' && nest == 0) {
                hole.marks = hole.text.substr(k + 1);
                hole.hasMarks = true;
                hole.text.resize(k);
                break;
            }
        }
        out.push_back(std::move(hole));
    }
    flush();
    return out;
}

// C#-style interpolated string: $"Score: {score}". The raw inner text (with
// {expr} markers preserved) is stored; the parser splits and compiles it.
Token Lexer::InterpString() {
    const int sl = m_line, sc = m_col;
    Advance(); // '$'
    Advance(); // opening quote
    std::string s;
    int hole = 0;   // inside a {expr}: text in quotes there belongs to the expression ($"{ok ? "yes" : "no"}")
    while (!AtEnd() && (hole > 0 || Peek() != '"')) {
        if (Peek() == '\n' && hole > 0) break;
        if (hole > 0 && Peek() == '"') {   // a string inside the hole: copied as written, for the parser to read
            s += Advance();
            while (!AtEnd() && Peek() != '"' && Peek() != '\n') {
                if (Peek() == '\\') s += Advance();
                if (!AtEnd()) s += Advance();
            }
            if (AtEnd() || Peek() != '"') throw ScriptError("unterminated string", sl, sc);
            s += Advance();
            continue;
        }
        if (Peek() == '{') {
            if (hole == 0 && Peek(1) == '{') { s += Advance(); s += Advance(); continue; }   // {{ stays literal
            ++hole;
        } else if (Peek() == '}' && hole > 0) {
            --hole;
        }
        const int el = m_line, ec = m_col;
        char c = Advance();
        if (c == '\\' && !AtEnd() && hole == 0) { ScriptEscape(s, el, ec, true); continue; }
        s += c;
    }
    if (AtEnd()) throw ScriptError("unterminated string", sl, sc);
    Advance(); // closing quote
    return {Tok::InterpString, s, 0, m_line};
}

Token Lexer::TripleString(bool interp) {
    const int sl = m_line, sc = m_col;
    if (interp) Advance();                    // '$'
    Advance(); Advance(); Advance();          // the opening quotes
    if (Peek() == '\r' && Peek(1) == '\n') { Advance(); Advance(); }
    else if (Peek() == '\n') Advance();
    std::string s;
    while (!AtEnd() && !(Peek() == '"' && Peek(1) == '"' && Peek(2) == '"')) {
        const char c = Advance();
        if (c != '\r') s += c;
    }
    if (AtEnd()) throw ScriptError("unterminated string (\"\"\" with no closing \"\"\")", sl, sc);
    Advance(); Advance(); Advance();
    return {interp ? Tok::InterpString : Tok::String, s, 0, m_line};
}

Token Lexer::VerbatimString() {
    const int sl = m_line, sc = m_col;
    Advance(); Advance();   // @ and the opening quote
    std::string s;
    for (;;) {
        if (AtEnd()) {
            if (!m_opt.engine) throw ScriptError("unterminated string", sl, sc);
            Problem(sl, sc, "This text is never closed: add a closing \"");
            break;
        }
        const char c = Advance();
        if (c == '"') {
            if (Peek() == '"') { Advance(); s += '"'; continue; }
            break;
        }
        if (c != '\r') s += c;
    }
    return {Tok::String, s, 0, m_line};
}

Token Lexer::Ident() {
    std::string s = Word();
    // dotted names are a single token: Input.GetKeyDown,
    // Time.deltaTime, transform.position.x, gameObject.SetActive.
    while (Peek() == '.' && (std::isalpha((unsigned char)Peek(1)) || Peek(1) == '_')) {
        s += Advance();                                   // the '.'
        while (std::isalnum((unsigned char)Peek()) || Peek() == '_') s += Advance();
    }
    static const std::unordered_map<std::string, Tok> kw = {
        {"var", Tok::Var}, {"if", Tok::If}, {"else", Tok::Else},
        {"while", Tok::While}, {"for", Tok::For}, {"in", Tok::In},
        {"function", Tok::Function}, {"return", Tok::Return},
        {"true", Tok::True}, {"false", Tok::False},
        {"break", Tok::Break}, {"continue", Tok::Continue}};
    // `this.hp` stays one token. With no plain-class object in play it still
    // means the global `hp` (a component's fields are its globals). Inside a
    // method, `this.name` is that object's field, not a parameter of the same name.
    auto it = kw.find(s);
    return {it != kw.end() ? it->second : Tok::Ident, s, 0, m_line};
}

Token Lexer::Operator() {
    const int sl = m_line, sc = m_col;
    char c = Advance();
    auto two = [&](char n, Tok t) { if (Peek() == n) { Advance(); return Token{t, "", 0, m_line}; } return Token{Tok::End, "", 0, m_line}; };
    switch (c) {
        case '+': { if (Peek() == '+') { Advance(); return {Tok::Inc, "", 0, m_line}; }
                    auto t = two('=', Tok::PlusEq);  return t.type != Tok::End ? t : Token{Tok::Plus, "", 0, m_line}; }
        case '-': { if (Peek() == '-') { Advance(); return {Tok::Dec, "", 0, m_line}; }
                    if (Peek() == '>' && !m_opt.engine) { Advance(); return {Tok::ResultArrow, "", 0, m_line}; }
                    auto t = two('=', Tok::MinusEq); return t.type != Tok::End ? t : Token{Tok::Minus, "", 0, m_line}; }
        case '*': { auto t = two('=', Tok::StarEq);  return t.type != Tok::End ? t : Token{Tok::Star, "", 0, m_line}; }
        case '/': { auto t = two('=', Tok::SlashEq); return t.type != Tok::End ? t : Token{Tok::Slash, "", 0, m_line}; }
        case '%': { auto t = two('=', Tok::PercentEq); return t.type != Tok::End ? t : Token{Tok::Percent, "", 0, m_line}; }
        case '^': if (!m_opt.engine) return {Tok::BitXor, "", 0, m_line}; break;   // the engine dialect has no bit operators
        case '~': if (!m_opt.engine) return {Tok::BitNot, "", 0, m_line}; break;
        case '(': return {Tok::LParen, "", 0, m_line};
        case ')': return {Tok::RParen, "", 0, m_line};
        case '{': return {Tok::LBrace, "", 0, m_line};
        case '}': return {Tok::RBrace, "", 0, m_line};
        case '[': return {Tok::LBracket, "", 0, m_line};
        case ']': return {Tok::RBracket, "", 0, m_line};
        case '?':
            if (Peek() == '?') {
                Advance();
                if (Peek() == '=') { Advance(); return {Tok::QuestionQuestionEq, "", 0, m_line}; }
                return {Tok::QuestionQuestion, "", 0, m_line};
            }
            // the engine dialect: `a ? .5f : 1` stays a ternary
            if (Peek() == '.' && !(m_opt.engine && std::isdigit((unsigned char)Peek(1)))) { Advance(); return {Tok::QuestionDot, "", 0, m_line}; }
            return {Tok::Question, "", 0, m_line};
        case ':': return {Tok::Colon, "", 0, m_line};
        case ',': return {Tok::Comma, "", 0, m_line};
        case ';': return {Tok::Semicolon, "", 0, m_line};
        case '.': return {Tok::Dot, "", 0, m_line};
        case '=': { if (Peek() == '>') { Advance(); return {Tok::Arrow, "", 0, m_line}; }
                    auto t = two('=', Tok::Eq); return t.type != Tok::End ? t : Token{Tok::Assign, "", 0, m_line}; }
        case '!': { auto t = two('=', Tok::Ne); return t.type != Tok::End ? t : Token{Tok::Not, "", 0, m_line}; }
        case '<': { auto t = two('=', Tok::Le); return t.type != Tok::End ? t : Token{Tok::Lt, "", 0, m_line}; }
        case '>': { auto t = two('=', Tok::Ge); return t.type != Tok::End ? t : Token{Tok::Gt, "", 0, m_line}; }
        case '&': if (Peek() == '&') { Advance(); return {Tok::And, "", 0, m_line}; } if (!m_opt.engine) return {Tok::BitAnd, "", 0, m_line}; break;
        case '|': if (Peek() == '|') { Advance(); return {Tok::Or, "", 0, m_line}; } if (!m_opt.engine) return {Tok::BitOr, "", 0, m_line}; break;
        case '@': if (m_opt.attributes) return {Tok::At, "", 0, m_line}; break;
    }
    if (!m_opt.engine) throw ScriptError(std::string("unexpected character '") + c + "'", sl, sc);
    if (m_opt.csharp) Problem(sl, sc, std::string("C# feature '") + c + "' (bit operators, pointers, ~, ^) isn't supported yet");
    else Problem(sl, sc, std::string("'") + c + "' isn't used in OkayScript");
    return {Tok::End, "", 0, m_line};
}

// ---- The engine dialect (LexOptions::engine) ----------------------------------------------------------------------
// The engine front end's rules (engine/src/Script: "okayscript-next" and C#), moved here from
// engine/src/Script/Lexer.cpp with the same tokens, messages and positions. Errors are kept and reading goes on.

namespace {
// $"..." can hold $"..." in its { }, each lexed by a nested Lexer: cap how deep.
constexpr int kMaxInterpNesting = 16;
constexpr std::size_t npos = std::string::npos;

// Index just past the string literal ("..." or $"...") starting at src[j], or npos if it doesn't close on this line
// or nests deeper than allowed.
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

Token MakeTok(Tok type, std::string text, int line, int col) {
    Token t{type, std::move(text), 0, line};
    t.column = col;
    return t;
}
} // namespace

void Lexer::Problem(int line, int col, const std::string& msg) { m_problems.push_back({msg, line, col}); }

std::vector<Token> Lexer::ScanEngine() {
    std::vector<Token> out;
    while (!AtEnd()) {
        const char c = Peek();
        if (c == '\n') m_lineStart = true;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { Advance(); continue; }
        const bool atLineStart = m_lineStart;
        m_lineStart = false;
        const int line = m_line, col = m_col;
        if (m_opt.csharp && c == '#' && atLineStart) { EngineDirective(); continue; }
        if (m_opt.csharp && c == '\'') { out.push_back(EngineChar()); continue; }
        if (m_opt.csharp && c == '@' && Peek(1) == '"') {
            Token t = VerbatimString();
            t.line = line;
            t.column = col;
            out.push_back(std::move(t));
            continue;
        }
        // C#: @name is the name itself (a keyword used as a name)
        if (m_opt.csharp && c == '@' && (std::isalpha((unsigned char)Peek(1)) || Peek(1) == '_')) { Advance(); continue; }
        if (c == '/' && Peek(1) == '/') { while (!AtEnd() && Peek() != '\n') Advance(); continue; }
        if (c == '/' && Peek(1) == '*') {
            if (!SkipBlockComment()) { Problem(line, col, "This comment is never closed: add */"); break; }
            continue;
        }
        if (std::isalpha((unsigned char)c) || c == '_') { out.push_back(MakeTok(Tok::Ident, Word(), line, col)); continue; }
        if (std::isdigit((unsigned char)c) || (c == '.' && std::isdigit((unsigned char)Peek(1)))) { out.push_back(EngineNumber()); continue; }
        if (c == '$' && Peek(1) == '"') { EngineInterp(out); continue; }
        if (c == '"') { out.push_back(EngineString()); continue; }
        const std::size_t start = m_pos;
        Token t = Operator();
        if (t.type == Tok::End) continue;   // an unknown character: a problem, already kept
        t.text = m_src.substr(start, m_pos - start);
        t.line = line;
        t.column = col;
        out.push_back(std::move(t));
    }
    out.push_back(MakeTok(Tok::End, "", m_line, m_col));
    return out;
}

// C# (ECMA-334 6.5, pre-processing directives): #region / #endregion / #pragma only name or tune parts of the file,
// so the line is skipped; the conditional ones (#if, #define...) are not supported yet.
void Lexer::EngineDirective() {
    const int line = m_line, col = m_col;
    std::string dir;
    Advance();
    while (std::isalpha((unsigned char)Peek())) dir += Advance();
    if (dir != "region" && dir != "endregion" && dir != "pragma" && dir != "nullable")
        Problem(line, col, "C# feature '#" + dir + "' isn't supported yet (only #region, #endregion and #pragma lines are)");
    while (!AtEnd() && Peek() != '\n') Advance();
}

// C#: 'c' is a char (ECMA-334 6.4.5.5): one letter, or an escape (\n \t \r \0 \\ \' \").
Token Lexer::EngineChar() {
    const int line = m_line, col = m_col;
    Advance();
    std::string ch;
    bool closed = false, bad = false;
    while (!AtEnd() && Peek() != '\n') {
        const char d = Advance();
        if (d == '\'') { closed = true; break; }
        if (d == '\\' && !AtEnd() && Peek() != '\n') {
            const char e = Advance();
            if (e == '0') ch += std::string(1, '\0');
            else if (!SimpleEscape(e, ch)) bad = true;   // C#: \r and \' are escapes too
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
    if (!closed) Problem(line, col, "This char is never closed: add a closing '");
    else if (bad) Problem(line, col, "This char has an escape C# scripts don't know (use \\n, \\t, \\r, \\0, \\\\, \\' or \\\")");
    else if (ch.empty()) Problem(line, col, "A char holds one letter: '' is empty");
    else if (ch.size() != len) Problem(line, col, "A char holds one letter, like 'a': for text use double quotes, \"" + ch + "\"");
    return MakeTok(Tok::Char, ch, line, col);
}

Token Lexer::EngineNumber() {
    const int line = m_line, col = m_col;
    Token t = MakeTok(Tok::Number, "", line, col);
    while (std::isdigit((unsigned char)Peek())) t.text += Advance();
    if (Peek() == '.' && std::isdigit((unsigned char)Peek(1))) {
        t.isFloat = true;
        t.text += Advance();
        while (std::isdigit((unsigned char)Peek())) t.text += Advance();
    }
    if (Peek() == 'f' || Peek() == 'F') { Advance(); t.isFloat = true; }   // 5f is a float, like 5.0
    else if (m_opt.csharp && (Peek() == 'd' || Peek() == 'D' || Peek() == 'm' || Peek() == 'M')) { Advance(); t.isFloat = true; }   // C#: double and decimal numbers are floats here
    else if (m_opt.csharp && (Peek() == 'L' || Peek() == 'l' || Peek() == 'u' || Peek() == 'U')) {
        std::string rest;
        while (std::isalnum((unsigned char)Peek())) rest += Advance();
        Problem(line, col, "C# feature 'long / unsigned numbers' isn't supported yet: '" + t.text + rest + "' must be an int (" + t.text + ")");
    }
    if (std::isalpha((unsigned char)Peek()) || Peek() == '_') {
        const std::string rest = Word();
        Problem(line, col, "'" + t.text + rest + "' isn't a number. Numbers are written like 5, 2.5 or 2.5f" +
                           std::string(m_opt.csharp && (rest[0] == 'x' || rest[0] == 'X' || rest[0] == 'b' || rest[0] == 'B') && t.text == "0"
                                       ? " (C# feature 'hexadecimal and binary numbers' isn't supported yet)" : ""));
    }
    return t;
}

Token Lexer::EngineString() {
    Token t = MakeTok(Tok::String, "", m_line, m_col);
    Advance();
    bool closed = false;
    while (!AtEnd()) {
        const char d = Advance();
        if (d == '"') { closed = true; break; }
        if (d == '\n') break;
        if (d == '\\' && !AtEnd() && Peek() != '\n') {   // a \ at the end of the line escapes nothing
            const char e = Advance();
            if (!SimpleEscape(e, t.text))
                Problem(m_line, m_col - 2, std::string("'\\") + e + "' isn't an escape OkayScript knows (use \\n, \\t, \\\" or \\\\)");
            continue;
        }
        t.text += d;
    }
    if (!closed) Problem(t.line, t.column, "This text is never closed: add a closing \"");
    return t;
}

// $"text {expr} {num:F2} {{braces}}": the literal parts are Tok::String tokens, each { } is lexed on its own and its
// tokens sit between InterpHole and InterpHoleEnd, all inside InterpBegin ... InterpEnd.
void Lexer::EngineInterp(std::vector<Token>& out) {
    const int beginLine = m_line, beginCol = m_col;
    out.push_back(MakeTok(Tok::InterpBegin, "$\"", beginLine, beginCol));
    Advance(); Advance();
    std::string lit;
    int litLine = m_line, litCol = m_col;
    auto flush = [&]() {
        if (lit.empty()) return;
        out.push_back(MakeTok(Tok::String, std::move(lit), litLine, litCol));
        lit.clear();
    };
    bool closed = false, broken = false;
    while (!AtEnd() && Peek() != '\n') {
        const char d = Peek();
        if (lit.empty()) { litLine = m_line; litCol = m_col; }
        if (d == '"') { Advance(); closed = true; break; }
        if (d == '\\' && m_pos + 1 < m_src.size() && Peek(1) != '\n') {   // a \ at the end of the line escapes nothing
            Advance();
            const char e = Advance();
            if (!SimpleEscape(e, lit))
                Problem(m_line, m_col - 2, std::string("'\\") + e + "' isn't an escape OkayScript knows (use \\n, \\t, \\\" or \\\\)");
            continue;
        }
        if ((d == '{' || d == '}') && Peek(1) == d) { lit += d; Advance(); Advance(); continue; }
        if (d == '}') { Problem(m_line, m_col, "A } on its own in $\"...\" is written }}"); Advance(); continue; }
        if (d != '{') { lit += Advance(); continue; }
        // A hole: find its '}' and any top-level ':' (a format), skipping nested text and brackets.
        flush();
        const int holeLine = m_line, holeCol = m_col;
        Advance();
        const std::size_t start = m_pos;
        const int exprLine = m_line, exprCol = m_col;
        std::size_t j = m_pos, colon = npos;
        int brackets = 0;
        bool ok = false, tooDeep = false;
        while (j < m_src.size() && m_src[j] != '\n') {
            const char h = m_src[j];
            if (h == '"' || (h == '$' && j + 1 < m_src.size() && m_src[j + 1] == '"')) {
                j = SkipString(m_src, j, m_depth + 1, tooDeep);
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
            Problem(holeLine, holeCol, tooDeep ? "This $\"...\" is nested too deeply" : "This { in $\"...\" is never closed");
            while (!AtEnd() && Peek() != '\n') Advance();
            broken = true;
            break;
        }
        const std::size_t exprEnd = colon != npos ? colon : j;
        const std::string expr = m_src.substr(start, exprEnd - start);
        const bool empty = expr.find_first_not_of(" \t") == npos;
        if (empty) {
            Problem(holeLine, holeCol, "Empty { } in $\"...\": put a value inside, like {score}");
        } else {
            out.push_back(MakeTok(Tok::InterpHole, "{", holeLine, holeCol));
            // The { } is on this line, so its tokens and problems only move right.
            Lexer sub(expr, m_opt);
            sub.m_depth = m_depth + 1;
            std::vector<Token> inner = sub.ScanEngine();
            inner.pop_back();   // its End
            for (Token& k : inner) { k.line = exprLine; k.column += exprCol - 1; out.push_back(std::move(k)); }
            for (LexProblem& g : sub.m_problems) { g.line = exprLine; g.column += exprCol - 1; m_problems.push_back(std::move(g)); }
            if (colon != npos)
                out.push_back(MakeTok(Tok::InterpFormat, m_src.substr(colon + 1, j - colon - 1), exprLine, exprCol + (int)(colon + 1 - start)));
        }
        while (m_pos < j) Advance();
        Token he = MakeTok(Tok::InterpHoleEnd, "}", m_line, m_col);
        Advance();
        if (!empty) out.push_back(std::move(he));
    }
    flush();
    if (!closed && !broken) Problem(beginLine, beginCol, "This text is never closed: add a closing \"");
    out.push_back(MakeTok(Tok::InterpEnd, "", m_line, m_col));
}

int BuildFlagValueKind(const std::string& v) {
    if (v == "true" || v == "false") return 0;
    bool whole = !v.empty(), real = !v.empty(), dot = false;
    for (std::size_t k = 0; k < v.size(); ++k) {
        const char ch = v[k];
        if (ch == '-' && k == 0 && v.size() > 1) continue;
        if (ch == '.' && !dot) { dot = true; whole = false; continue; }
        if (!std::isdigit(static_cast<unsigned char>(ch))) whole = real = false;
    }
    return whole ? 1 : real ? 2 : 3;
}

} // namespace okayscript
