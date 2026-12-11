#pragma once
// The OkayScript lexer: source text -> tokens (Token.hpp). Throws ScriptError (with line and column) on an
// unterminated string or character literal and on a character that starts no token.
// Moved unchanged from engine/src/Scripting/OkayScriptVMInternal.hpp; the engine's OkayScriptVM uses this class.
#include "okayscript/Error.hpp"
#include "okayscript/Token.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace okayscript {

/// One piece of the inner text of an interpolated string ($"..."): literal text, or a hole `{expr}` / `{expr:marks}`.
struct InterpPiece {
    bool hole = false;
    std::string text;       ///< the literal text, or the hole's expression
    std::string marks;      ///< a hole's format marks (the text after its ':'), "" for none
    bool hasMarks = false;  ///< a ':' was written (`{x:}` has empty marks)
    bool closed = true;     ///< a hole whose `}` was found
    std::size_t at = 0;     ///< where `text` starts in the inner text (a hole: its first byte after `{`)
};

/// Split the inner text of an interpolated string (the Tok::InterpString token, or the source between the quotes) into
/// literal text and holes, the one splitter of the script parser and the native compiler. `{{` and `}}` are one brace.
/// A hole ends at the `}` that closes it (braces inside it nest; text in quotes inside it is skipped); its marks are
/// what follows the first ':' outside brackets and quotes, unless a `?` comes first (`{ok ? "y" : "n"}`).
/// `rawEscapes`: the text still has its backslash escapes (the native compiler decodes them itself): a backslash and
/// the byte after it stay together in literal text, so `\{` is not a hole.
std::vector<InterpPiece> SplitInterpolation(const std::string& text, bool rawEscapes);

/// What a build flag's value (`-D NAME=VALUE`, design notes 157 and 195) is: 0 `true`/`false`, 1 a whole number (`5`,
/// `-2`), 2 a number with a fraction (`-0.5`), 3 text. The native compiler and the script VM read it the same way.
int BuildFlagValueKind(const std::string& value);

/// The escape that starts at s[i] (a backslash) in a string or a character literal (`what`: "string" or "character
/// literal"): its code point, with i moved past it. Returns "" or the error's message. \n \t \r \0 \\ \" \' and
/// \u{1 to 6 hex digits} (a code point that is a character: at most 10FFFF, not D800 to DFFF), and \xHH (two hex
/// digits, one byte: 00 to 7F the ASCII character; 80 to FF set *rawByte, the byte goes in the text as itself, and
/// with no rawByte, a character literal, they are refused); any other is an error.
/// The one reader of escapes: the lexer's strings, interpolated strings and character literals, and the native
/// compiler's interpolated strings (which keep their source text for the positions of their holes).
std::string ReadEscape(const std::string& s, std::size_t& i, std::uint32_t& cp, const char* what,
                       bool* rawByte = nullptr);

/// How the lexer reads. The default is the language of the script VM and the native compiler.
///
/// `engine` is the dialect of the engine's typed front end (engine/src/Script: the "okayscript-next" scripts and
/// C#), which reads through this same lexer since 2026-12-05 (one lexer; docs/status/duplicates_script_render.md,
/// step 1). Its differences from the default, kept so the engine's scripts read exactly as before:
///   - words are always Tok::Ident: no keywords (the engine parser has its own words) and no dotted names;
///   - numbers are an int or a float (Token::isFloat), no `0..n` or `123L`, a letter after a number is an error;
///   - "text" ends at the line's end, and an escape other than \n \t \" \\ is an error;
///   - $"..." is split here into Tok::InterpBegin ... Tok::InterpEnd, each {hole} lexed on its own;
///   - no # comments, no """...""", no bit operators, no `->`; an unclosed /* is an error; '\r' counts as a column;
///   - operator tokens carry their spelling in `text`;
///   - an error does not stop the lexer: it is kept (Problems()) and reading goes on.
/// `csharp` (with `engine`): C#'s extra forms: #region lines, 'c' chars, @"verbatim" text, @name, 2.5d / 2.5m numbers.
struct LexOptions {
    bool attributes = false;  ///< '@' before a name is Tok::At (the native compiler's attributes, `@packed`)
    bool engine = false;      ///< the engine front end's dialect (above)
    bool csharp = false;      ///< with `engine`: C#'s extra forms
};

/// One error the engine dialect found (it keeps reading). The message is a std::string, not a ScriptError: a char
/// literal's text, a NUL byte included, is quoted back in it.
struct LexProblem {
    std::string message;
    int line = 0;
    int column = 0;
};

class Lexer {
public:
    /// `src` must outlive the Lexer (it is read in place).
    explicit Lexer(const std::string& src) : m_src(src) {}
    /// `attributes`: '@' before a name is Tok::At (the native compiler's attributes, `@packed`); the VM's scripts have none.
    Lexer(const std::string& src, bool attributes) : m_src(src) { m_opt.attributes = attributes; }
    Lexer(const std::string& src, const LexOptions& opt) : m_src(src), m_opt(opt) {}

    /// Every token in the source, ending with one Tok::End.
    std::vector<Token> Scan();
    /// The engine dialect's errors (message, line, column), in the order found. The default dialect throws instead.
    const std::vector<LexProblem>& Problems() const { return m_problems; }

private:
    bool AtEnd() const;
    char Peek(int o = 0) const;
    char Advance();
    void SkipTrivia();
    Token Number();
    Token String();
    Token CharLiteral();
    Token InterpString();
    /// """text""" (and $"""..."""): many lines, no escapes; a line break right after the opening quotes is dropped.
    Token TripleString(bool interp);
    /// @"text": C#'s verbatim string, many lines, no escapes, "" is one quote.
    Token VerbatimString();
    Token Ident();
    /// An operator or punctuation. In the engine dialect an unknown character is a problem, and the token is Tok::End
    /// (nothing to add).
    Token Operator();
    std::string Word();            ///< letters, digits and '_' from here
    bool SkipBlockComment();       ///< at "/*": past the "*/"; false when the file ends first
    bool SimpleEscape(char e, std::string& out) const;   ///< \n \t \" \\ (and \r \' in C#): appended, true
    /// A script file's escape whose backslash (at line, col) was just read, read by ReadEscape and appended as UTF-8; an error is
    /// thrown at the backslash. `interp`: a { or } from \u{..} is doubled.
    void ScriptEscape(std::string& out, int line, int col, bool interp);
    /// The cursor moved to byte `to` of the source (after a read that did not go through Advance).
    void AdvanceTo(std::size_t to);

    // The engine dialect (LexOptions::engine)
    std::vector<Token> ScanEngine();
    void Problem(int line, int col, const std::string& msg);
    void EngineDirective();
    Token EngineChar();
    Token EngineNumber();
    Token EngineString();
    void EngineInterp(std::vector<Token>& out);

    const std::string& m_src;
    LexOptions m_opt;
    std::vector<LexProblem> m_problems;
    int m_depth = 0;          ///< engine dialect: how deep inside $"..." holes this source is
    bool m_lineStart = true;  ///< engine dialect: only spaces so far on this line (C#'s # lines start one)
    std::size_t m_pos = 0;
    int m_line = 1;
    int m_col = 1;
};

} // namespace okayscript
