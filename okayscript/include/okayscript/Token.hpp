#pragma once
// OkayScript tokens: what the lexer (Lexer.hpp) turns source text into. Engine-independent (C++17 standard library only).
// Moved unchanged from engine/src/Scripting/OkayScriptVMInternal.hpp (the engine's OkayScriptVM uses these same types).
#include <cstddef>
#include <string>
#include <vector>

namespace okayscript {

enum class Tok {
    End, Number, String, InterpString, Ident,
    Var, If, Else, While, For, In, Function, Return, True, False, Break, Continue,
    Question, Colon, QuestionQuestion, QuestionQuestionEq, QuestionDot,
    Plus, Minus, Star, Slash, Percent,
    Assign, PlusEq, MinusEq, StarEq, SlashEq, Inc, Dec,
    Eq, Ne, Lt, Gt, Le, Ge, Not, And, Or,
    LParen, RParen, LBrace, RBrace, LBracket, RBracket, Comma, Semicolon,
    Dot,  // a '.' after ')' or ']' — member access on an expression: (a + b).magnitude
    PercentEq, BitAnd, BitOr, BitXor, Arrow,  // Arrow: '=>' (lambdas)
    // Added 2026-11-30 (bytecode format 3). Shl and Shr are never made by the lexer (`>>` would break generics such as
    // List<List<int>>): the parser joins two touching '<' or '>' into one. Is: `value is Type`.
    BitNot, Shl, Shr, Is,
    // Added 2026-12-05: '->' before a function's result type (`function Add(int a, int b) -> int`).
    ResultArrow,
    // Added 2026-12-05 (native compiler only, round E3): '@' before an attribute's name (`@packed`, `@align(16)`). The
    // script VM's lexer never makes it ('@' there is still an unexpected character), so its bytecode is unchanged.
    At,
    // Added 2026-12-05 (one lexer, docs/status/duplicates_script_render.md step 1): made only in the engine dialect
    // (LexOptions::engine, the engine front end in engine/src/Script). Char: C#'s 'a'. A $"..." there is InterpBegin,
    // String parts and InterpHole <tokens> [InterpFormat] InterpHoleEnd, then InterpEnd. The VM and the native compiler
    // never see them. Since 2026-12-08 (one reading of numbers, escapes and characters, LANGUAGE_COMPLETENESS U-2,
    // U-3) the default dialect makes Char too: a character literal ('a', '\n', '\u{1F600}'), its code point in
    // `number` and its UTF-8 bytes in `text`.
    Char, InterpBegin, InterpHole, InterpFormat, InterpHoleEnd, InterpEnd
};

/// A number token (default dialect): `text` is its spelling ("42", "2.5", "1e-7", ".5"), except that a hex or binary
/// whole number (0xFF, 0b101) has its decimal digits ("255", "5"), so a whole number's text is always decimal digits;
/// `number` is its value as a double; `isFloat` says it has a fraction or an exponent. The lexer has already refused a
/// malformed number (1.2.3, 0x1G, 12abc, a value too large for a double, hex or binary past 64 bits).
struct Token {
    Tok type;
    std::string text;
    double number = 0.0;
    int line = 0;
    bool suffix = false;   ///< a number written with a C# suffix (5f, 2d)
    bool isLong = false;   ///< a whole number written with the suffix L (123L): a 64-bit integer
    int column = 0;        ///< 1-based column where this token starts
    bool isFloat = false;  ///< a number with a fraction or an exponent (2.5, 1e3), or (engine dialect) a float suffix (5f)
};

/// A short readable name for a token kind ("number", "'+'", "end of file"), for error messages and tests.
const char* TokName(Tok t);

/// Whether the word `repeat` at t[at] starts a loop (`repeat N { }`, `repeat { } until (c)`; design notes 112 and 125),
/// for the native compiler's parser and the script VM's alike: followed, on its line, by `{`, a number, a name other
/// than `in`, `-`, `~`, or a `(` when a `{` outside brackets comes later on that line before any `=`. So `repeat`
/// stays a usable name: `repeat = 1`, `repeat += 2`, `repeat(x)`. The caller checks the word and the statement start;
/// the token list ends with Tok::End.
inline bool RepeatStartsLoop(const std::vector<Token>& t, std::size_t at) {
    if (at + 1 >= t.size()) return false;
    const Token& n = t[at + 1];
    const int line = t[at].line;
    if (n.line != line) return false;
    if (n.type == Tok::LBrace || n.type == Tok::Number || n.type == Tok::Minus || n.type == Tok::BitNot) return true;
    if (n.type == Tok::Ident) return n.text != "in";
    if (n.type != Tok::LParen) return false;
    int depth = 0;
    for (std::size_t i = at + 1; i < t.size() && t[i].type != Tok::End && t[i].line == line; ++i) {
        const Tok k = t[i].type;
        if (k == Tok::LParen || k == Tok::LBracket) ++depth;
        else if (k == Tok::RParen || k == Tok::RBracket) --depth;
        else if (depth == 0 && k == Tok::LBrace) return true;
        else if (depth == 0 && (k == Tok::Assign || k == Tok::PlusEq || k == Tok::MinusEq || k == Tok::StarEq ||
                                k == Tok::SlashEq || k == Tok::PercentEq))
            return false;
    }
    return false;
}

} // namespace okayscript
