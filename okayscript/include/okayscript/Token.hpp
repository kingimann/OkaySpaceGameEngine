#pragma once
// OkayScript tokens: what the lexer (Lexer.hpp) turns source text into. Engine-independent (C++17 standard library only).
// Moved unchanged from engine/src/Scripting/OkayScriptVMInternal.hpp (the engine's OkayScriptVM uses these same types).
#include <string>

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
    // never see them.
    Char, InterpBegin, InterpHole, InterpFormat, InterpHoleEnd, InterpEnd
};

struct Token {
    Tok type;
    std::string text;
    double number = 0.0;
    int line = 0;
    bool suffix = false;   ///< a number written with a C# suffix (5f, 2d)
    bool isLong = false;   ///< a whole number written with the suffix L (123L): a 64-bit integer
    int column = 0;        ///< 1-based column where this token starts
    bool isFloat = false;  ///< engine dialect only: a number with a fraction or a float suffix (2.5, 5f); else an int
};

/// A short readable name for a token kind ("number", "'+'", "end of file"), for error messages and tests.
const char* TokName(Tok t);

} // namespace okayscript
