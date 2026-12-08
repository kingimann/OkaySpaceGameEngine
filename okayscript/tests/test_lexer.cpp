// The OkayScript lexer: every token kind, its line and column, comments, and lexer errors with their line.
#include "TestKit.hpp"
#include "okayscript/Lexer.hpp"
#include <vector>

using namespace okayscript;

static std::vector<Token> Lex(const std::string& s) { Lexer lx(s); return lx.Scan(); }
static std::vector<Tok> Kinds(const std::string& s) {
    std::vector<Tok> k;
    for (auto& t : Lex(s)) k.push_back(t.type);
    return k;
}
static std::string KindsText(const std::string& s) {
    std::string out;
    for (Tok t : Kinds(s)) { if (!out.empty()) out += ' '; out += TokName(t); }
    return out;
}

int main() {
    TEST("every operator and punctuation token");
    CHECK_EQ(KindsText("+ - * / % = += -= *= /= %= ++ --"),
             std::string("'+' '-' '*' '/' '%' '=' '+=' '-=' '*=' '/=' '%=' '++' '--' end of file"));
    CHECK_EQ(KindsText("== != < > <= >= ! && || & | ^"),
             std::string("'==' '!=' '<' '>' '<=' '>=' '!' '&&' '||' '&' '|' '^' end of file"));
    CHECK_EQ(KindsText("( ) { } [ ] , ; : ? ?? ?\?= ?. . =>"),
             std::string("'(' ')' '{' '}' '[' ']' ',' ';' ':' '?' '?\?' '?\?=' '?.' '.' '=>' end of file"));

    TEST("keywords and identifiers");
    CHECK_EQ(KindsText("var if else while for in function return true false break continue"),
             std::string("'var' 'if' 'else' 'while' 'for' 'in' 'function' 'return' 'true' 'false' 'break' 'continue' end of file"));
    {
        auto t = Lex("score _x foreach switch");
        CHECK_EQ(t.size(), (std::size_t)5);
        CHECK(t[0].type == Tok::Ident && t[0].text == "score");
        CHECK(t[1].type == Tok::Ident && t[1].text == "_x");
        CHECK(t[2].type == Tok::Ident && t[2].text == "foreach");   // statement words the parser reads as identifiers
        CHECK(t[3].type == Tok::Ident && t[3].text == "switch");
    }
    TEST("a dotted name is one identifier token");
    {
        auto t = Lex("xs.Count Math.PI (a).b");
        CHECK(t[0].type == Tok::Ident && t[0].text == "xs.Count");
        CHECK(t[1].type == Tok::Ident && t[1].text == "Math.PI");
        CHECK(t[2].type == Tok::LParen);
        CHECK(t[4].type == Tok::RParen);
        CHECK(t[5].type == Tok::Dot);   // after ')' the '.' is its own token
        CHECK(t[6].type == Tok::Ident && t[6].text == "b");
    }

    TEST("numbers");
    {
        auto t = Lex("42 3.5 .25 7f 2d");
        CHECK(t[0].type == Tok::Number && t[0].number == 42.0);
        CHECK(t[1].type == Tok::Number && t[1].number == 3.5);
        CHECK(t[2].type == Tok::Number && t[2].number == 0.25);
        CHECK(t[3].type == Tok::Number && t[3].number == 7.0 && t[3].suffix);
        CHECK(t[4].type == Tok::Number && t[4].number == 2.0 && t[4].suffix);
        CHECK(!t[0].suffix);
    }
    TEST("strings, escapes, char literals, interpolated strings");
    {
        auto t = Lex("\"a\\tb\\n\\\"q\\\"\" 'x' '\\n' $\"hi {name}\"");
        CHECK(t[0].type == Tok::String);
        CHECK_EQ(t[0].text, std::string("a\tb\n\"q\""));
        CHECK(t[1].type == Tok::Char && t[1].text == "x" && t[1].number == 'x');   // a code point (U-3)
        CHECK(t[2].type == Tok::Char && t[2].text == "\n" && t[2].number == 10);
        CHECK(t[3].type == Tok::InterpString);
        CHECK_EQ(t[3].text, std::string("hi {name}"));
    }
    TEST("comments are skipped: //, /* */ and #");
    CHECK_EQ(KindsText("1 // two\n/* three\nfour */ 5 # six\n7"), std::string("number number number end of file"));

    TEST("lines and columns");
    {
        auto t = Lex("var a = 1\n  b += 2\n\n/* x\n y */ c");
        CHECK_EQ(t[0].line, 1); CHECK_EQ(t[0].column, 1);
        CHECK_EQ(t[1].line, 1); CHECK_EQ(t[1].column, 5);
        CHECK_EQ(t[4].line, 2); CHECK_EQ(t[4].column, 3);   // b
        CHECK_EQ(t[5].line, 2); CHECK_EQ(t[5].column, 5);   // +=
        CHECK_EQ(t[7].line, 5); CHECK_EQ(t[7].text, std::string("c"));
        CHECK_EQ(t.back().type == Tok::End, true);
    }

    TEST("lexer errors carry their line and column");
    {
        auto err = [](const std::string& s, int& line, int& col) {
            try { Lex(s); } catch (const ScriptError& e) { line = e.line; col = e.column; return std::string(e.what()); }
            return std::string("no error");
        };
        int line = 0, col = 0;
        CHECK_EQ(err("var a = 1\nvar s = \"open", line, col), std::string("unterminated string"));
        CHECK_EQ(line, 2); CHECK_EQ(col, 9);
        CHECK_EQ(err("x\n\n  y @ z", line, col), std::string("unexpected character '@'"));
        CHECK_EQ(line, 3); CHECK_EQ(col, 5);
        CHECK_EQ(err("'ab", line, col), std::string("unterminated character literal"));
        CHECK_EQ(line, 1);
        CHECK_EQ(err("\n$\"never closed", line, col), std::string("unterminated string"));
        CHECK_EQ(line, 2);
    }
    TEST("a number too large or too close to zero for a double is a lexer error at the number");
    {
        // std::stod throws std::out_of_range for these; it used to escape the lexer (the native compiler stopped with
        // an uncaught exception; the CLI said "bad number: stod" with no line).
        auto err = [](const std::string& s, int& line, int& col) {
            try { Lex(s); } catch (const ScriptError& e) { line = e.line; col = e.column; return std::string(e.what()); }
            catch (const std::exception& e) { return std::string("other exception: ") + e.what(); }
            return std::string("no error");
        };
        int line = 0, col = 0;
        CHECK_EQ(err("x = 1\n  y = " + std::string(400, '9') + ".5", line, col), std::string("number out of range"));
        CHECK_EQ(line, 2); CHECK_EQ(col, 7);
        CHECK_EQ(err("0." + std::string(400, '0') + "1", line, col), std::string("number out of range"));
        CHECK_EQ(line, 1); CHECK_EQ(col, 1);
        CHECK_EQ(err("0." + std::string(400, '0') + " 1e308 " + std::string(308, '9'), line, col), std::string("no error"));
        CHECK_EQ(err("x = 1e309", line, col), std::string("number out of range"));   // an exponent is read now (U-2)
        CHECK_EQ(line, 1); CHECK_EQ(col, 5);
    }
    TEST("one reading of numbers with the native compiler: exponents, hex, binary, ranges, malformed numbers (U-2)");
    {
        auto t = Lex("1e3 1.5e-7 2E+2 0xFF 0b101 0x9E3779B1 0xFFFFFFFFFFFFFFFF 7");
        CHECK(t[0].type == Tok::Number && t[0].number == 1000.0 && t[0].isFloat && t[0].text == "1e3");
        CHECK(t[1].number == 1.5e-7 && t[1].isFloat);
        CHECK(t[2].number == 200.0 && t[2].text == "2E+2");
        CHECK(t[3].number == 255.0 && t[3].text == "255" && !t[3].isFloat);   // a whole number's text is decimal
        CHECK(t[4].number == 5.0 && t[4].text == "5");
        CHECK_EQ(t[5].text, std::string("2654435761"));
        CHECK_EQ(t[6].text, std::string("18446744073709551615"));
        CHECK(!t[7].isFloat);
        CHECK_EQ(KindsText("0..3"), std::string("number '.' '.' number end of file"));
        CHECK_EQ(KindsText("i..3"), std::string("identifier '.' '.' number end of file"));
        auto r = Lex("t.0.1 x(.5)");
        CHECK(r[1].type == Tok::Number && r[1].text == ".0.1");   // a tuple's items, read by the parser
        CHECK(r[4].type == Tok::Number && r[4].number == 0.5);
        auto err = [](const std::string& s, int& line, int& col) {
            try { Lex(s); } catch (const ScriptError& e) { line = e.line; col = e.column; return std::string(e.what()); }
            return std::string("no error");
        };
        int line = 0, col = 0;
        CHECK_EQ(err("x = 1.2.3", line, col), std::string("'1.2.3' is not a number (more than one '.')"));
        CHECK_EQ(col, 5);
        CHECK_EQ(err("print(0x12G4)", line, col), std::string("`0x12G4` is not a number: 'G' is not a base-16 digit"));
        CHECK_EQ(col, 7);
        CHECK_EQ(err("0b102", line, col), std::string("`0b102` is not a number: '2' is not a base-2 digit"));
        CHECK_EQ(err("0x1FFFFFFFFFFFFFFFF", line, col), std::string("`0x1FFFFFFFFFFFFFFFF` does not fit in unsigned long"));
        CHECK_EQ(err("a = 12abc", line, col), std::string("'12abc' is not a number"));
        CHECK_EQ(col, 5);
        CHECK_EQ(err("1_000", line, col), std::string("'1_000' is not a number"));
        CHECK_EQ(err("0x", line, col), std::string("'0x' is not a number"));
        CHECK_EQ(err("5fo", line, col), std::string("'5fo' is not a number"));
        CHECK_EQ(err("1.5L", line, col), std::string("a number with a fraction can't be a whole number (L)"));
    }
    TEST("character literals are one code point; one escape reader with the native compiler (U-3, S-11)");
    {
        auto t = Lex(R"('\u{1F600}' '\u{48}' '\\' '\'' '\0' )" "'\xc3\xa9'");
        CHECK(t[0].type == Tok::Char && t[0].number == 0x1F600 && t[0].text == "\xF0\x9F\x98\x80");
        CHECK(t[1].number == 'H');
        CHECK(t[2].number == '\\' && t[3].number == '\'' && t[4].number == 0 && t[4].text == std::string(1, '\0'));
        CHECK(t[5].number == 0xE9 && t[5].text == "\xc3\xa9");
        auto err = [](const std::string& s, int& line, int& col) {
            try { Lex(s); } catch (const ScriptError& e) { line = e.line; col = e.column; return std::string(e.what()); }
            return std::string("no error");
        };
        int line = 0, col = 0;
        CHECK_EQ(err("c = ''", line, col), std::string("an empty character literal"));
        CHECK_EQ(col, 5);
        CHECK_EQ(err("c = 'ab'", line, col), std::string("a character literal holds exactly one character"));
        CHECK_EQ(col, 5);
        CHECK_EQ(err("c = '\\q'", line, col), std::string("unknown escape `\\q` in a character literal"));
        CHECK_EQ(col, 5);
        CHECK_EQ(err("c = '\\u{D800}'", line, col), std::string("`\\u{D800}` is not a valid character"));
        CHECK_EQ(err("c = '\xff'", line, col), std::string("this character is not valid UTF-8"));
        CHECK_EQ(err("s = \"a\\u{110000}\"", line, col), std::string("`\\u{110000}` is not a valid character"));
        CHECK_EQ(col, 7);   // a string's escape error is at its backslash
    }
    TEST("a lexer error from a whole program is a SyntaxError with the line");
    CHECK_EQ(oktest::Run("print(1)\nprint(2)\nvar q = 5 ` 3"), std::string("ERROR syntax 3: unexpected character '`'"));
    TEST_RESULT();
}
