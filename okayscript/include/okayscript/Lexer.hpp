#pragma once
// The OkayScript lexer: source text -> tokens (Token.hpp). Throws ScriptError (with line and column) on an
// unterminated string or character literal and on a character that starts no token.
// Moved unchanged from engine/src/Scripting/OkayScriptVMInternal.hpp; the engine's OkayScriptVM uses this class.
#include "okayscript/Error.hpp"
#include "okayscript/Token.hpp"
#include <cstddef>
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

class Lexer {
public:
    /// `src` must outlive the Lexer (it is read in place).
    explicit Lexer(const std::string& src) : m_src(src) {}
    /// `attributes`: '@' before a name is Tok::At (the native compiler's attributes, `@packed`); the VM's scripts have none.
    Lexer(const std::string& src, bool attributes) : m_src(src), m_attributes(attributes) {}

    /// Every token in the source, ending with one Tok::End.
    std::vector<Token> Scan();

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
    Token Operator();

    const std::string& m_src;
    bool m_attributes = false;
    std::size_t m_pos = 0;
    int m_line = 1;
    int m_col = 1;
};

} // namespace okayscript
