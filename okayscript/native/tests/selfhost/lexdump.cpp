// lexdump (C++): the token dump of the C++ lexer, the reference the OkayScript port is compared with (design note
// 27; okayscript/native/selfhost/lexdump.okay prints the same format). Also writes the random inputs of the test.
//   lexdump --raw|--module FILE... | @LIST     okayscript/src/Lexer.cpp's Scan, or the native compiler's LexModule
//   lexdump --raw|--module --bench N FILE...   lex every file N times; print the counts only
//   lexdump --numbers FILE...                  each line through strtod: status (0, or 2 when errno is ERANGE), bits
//   lexdump --gen DIR COUNT SEED [REPO_LIST]   write COUNT random sources DIR/r<k>.okay (some are mutations of the
//                                              files listed in REPO_LIST) and DIR/numbers.txt (number texts)
// Dump, per file: "file PATH", then one line per token "KIND NAME LINE:COL s<suffix>l<isLong> BITS "TEXT"" (KIND the
// Tok number, NAME TokName, BITS the 16 hex digits of the f64 `number`), or one line "error CODE LINE:COL "MESSAGE""
// (CODE "-" for Scan). In quotes, printable ASCII stays except '"' and '\'; every other byte is \xHH.
// Our own code.
#include "ModuleParser.hpp"
#include "Diag.hpp"
#include "okayscript/CoreBuiltins.hpp"  // okayscript::detail::Rng, the language's own seedable generator
#include "okayscript/Lexer.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace okayscript;

namespace {

bool ReadFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

void Quoted(std::string& out, const std::string& s) {
    static const char* digits = "0123456789abcdef";
    out += '"';
    for (unsigned char c : s) {
        if (c >= 32 && c <= 126 && c != '"' && c != '\\') {
            out += static_cast<char>(c);
        } else {
            out += "\\x";
            out += digits[c >> 4];
            out += digits[c & 15];
        }
    }
    out += '"';
}

void Hex64(std::string& out, std::uint64_t v) {
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
    out += buf;
}

std::uint64_t Bits(double d) {
    std::uint64_t b;
    std::memcpy(&b, &d, 8);
    return b;
}

void DumpTokens(std::string& out, const std::vector<Token>& toks) {
    for (const Token& t : toks) {
        out += std::to_string(static_cast<int>(t.type)) + " " + TokName(t.type) + " " + std::to_string(t.line) + ":" +
               std::to_string(t.column) + (t.suffix ? " s1" : " s0") + (t.isLong ? "l1 " : "l0 ");
        Hex64(out, Bits(t.number));
        out += ' ';
        Quoted(out, t.text);
        out += '\n';
    }
}

void DumpError(std::string& out, const std::string& code, int line, int col, const std::string& message) {
    out += "error " + code + " " + std::to_string(line) + ":" + std::to_string(col) + " ";
    Quoted(out, message);
    out += '\n';
}

// The tokens (their count) or 0 after an error; the dump appended when `dump`.
std::size_t LexOne(const std::string& src, bool module, bool dump, std::string& out) {
    std::vector<Token> toks;
    try {
        if (module) {
            toks = native::LexModule(src);
        } else {
            Lexer lx(src);
            toks = lx.Scan();
        }
    } catch (const native::CompileError& e) {
        if (dump) DumpError(out, e.code, e.line, e.col, e.what());
        return 0;
    } catch (const ScriptError& e) {
        if (dump) DumpError(out, "-", e.line, e.column, e.what());
        return 0;
    }
    if (dump) DumpTokens(out, toks);
    return toks.size();
}

void DumpNumbers(const std::string& text, std::string& out) {
    std::size_t start = 0;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '\n') {
            if (i > start || i < text.size()) {
                std::string line = text.substr(start, i - start);
                // the whole line must be the number (ParseF64Status's rule); strtod reads a prefix, so check the end
                char* end = nullptr;
                errno = 0;
                double v = std::strtod(line.c_str(), &end);
                int status = errno == ERANGE ? 2 : 0;
                bool whole = !line.empty() && end == line.c_str() + line.size();
                // ParseF64Status's grammar: [sign] digits [. digits] [e [sign] digits], nothing else (no spaces,
                // inf, nan or hex)
                for (char c : line)
                    if (!(std::strchr("0123456789.eE+-", c))) whole = false;
                if (!whole) {
                    status = 1;
                    v = 0.0;
                }
                out += std::to_string(status) + " ";
                Hex64(out, Bits(v));
                out += '\n';
            }
            start = i + 1;
        }
    }
}

// ---- random inputs (the language's own SplitMix64 generator, okayscript::detail::Rng: any fixed sequence will do; not
// the engine's okay::Random, okayscript/ includes no engine header, okayscript/tests/check_no_engine.cmake)
struct Rng {
    okayscript::detail::Rng r;
    explicit Rng(std::uint64_t seed) { r.state = seed; }
    std::size_t Below(std::size_t n) { return n ? static_cast<std::size_t>(r.Next() % n) : 0; }
};

const char* const kPieces[] = {
    "module", "var", "if", "else", "while", "for", "in", "function", "return", "true", "false", "break", "continue",
    "is", "x", "_y", "a.b", "Input.GetKey", "a.", "a._b", "this.hp", "+", "-", "*", "/", "%", "=", "+=", "-=", "*=", "/=",
    "%=", "++", "--", "==", "!=", "<", ">", "<=", ">=", "!", "&&", "||", "&", "|", "^", "~", "=>", "->", "?", "??", "?\?=", "?.",
    ":", ",", ";", ".", "(", ")", "{", "}", "[", "]", "0", "1", "42", "007", "3.14", ".5", "5.", "1.2.3", "0..3", "1..",
    "i..3", "..", "...", "5f", "1.0f", "2d", "2D", "7F", "123L", "9l", "1.5L", "3Lx", "1e5", "1e", "1E+5", "1.5e-7",
    "2e+", "1e-x", "0x9E3779B1", "0XFF", "0b1011", "0B2", "0xG", "0x", "0b", "0xFFFFFFFFFFFFFFFF", "0x10000000000000000",
    "1_000", "\"\"", "\"a\"", "\"a\\nb\"", "\"\\t\\\"\\\\\"", "\"\\q\"", "\"\\r\\0\"", "\"\\u{1F600}\"", "\"\\u{}\"",
    "\"\\u{D800}\"", "\"\\u{110000}\"", "\"\\u{123456789}\"", "\"\\u1F\"", "\"open", "'a'", "'\\n'", "'\\0'", "'\\''", "''",
    "'ab'", "'\\u{e9}'", "'\\x'", "'\\x41'", "'\\x7f'", "'\\xE9'", "'\\x4'", "\"\\x41\\x4a\"",
    "\"\\xff\\xC3\\xA9\"", "\"\\x4\"", "\"\\xG1\"", "\"\\x\"",
    "'\xc3\xa9'", "'\xe2\x82\xac'", "'\xf0\x9f\x98\x80'", "'\xff'", "'\xc0\x80'", "'",
    "$\"a {b} c\"", "$\"{x ? \\\"y\\\" : \\\"z\\\"}\"", "$\"{{lit}}\"", "$\"{ \"in\" }\"", "$\"{\n\"", "$\"open",
    "\"\"\"\nmany\r\nlines\"\"\"", "$\"\"\"{v}\"\"\"", "\"\"\"open", "@\"verbatim \"\"q\"\" \\n\"", "@\"open",
    "// line comment\n", "/* block\n comment */", "/* open", "# hash\n", "\n", "\r\n", "\r", "\t", " ", "  ", "@", "`",
    "\\", "$", "\x01", "\xc3\xa9", "\xe2\x82\xac", "\xff", "\x80", "\xf0\x9f\x98\x80",
};

std::string RandomNumberText(Rng& r) {
    std::string s;
    std::size_t kind = r.Below(6);
    std::size_t len = kind == 0 ? 300 + r.Below(500) : 1 + r.Below(kind == 1 ? 40 : 18);
    if (r.Below(4) == 0) s += r.Below(2) ? "-" : "+";
    if (r.Below(3) == 0) s.append(r.Below(400), '0');
    for (std::size_t i = 0; i < len; ++i) s += static_cast<char>('0' + r.Below(10));
    if (r.Below(2)) {
        s += '.';
        if (r.Below(3) == 0) s.append(r.Below(400), '0');
        std::size_t f = r.Below(kind == 0 ? 800 : 25);
        for (std::size_t i = 0; i < f; ++i) s += static_cast<char>('0' + r.Below(10));
    }
    if (r.Below(2)) {
        s += r.Below(2) ? 'e' : 'E';
        if (r.Below(2)) s += r.Below(2) ? '-' : '+';
        long e = static_cast<long>(r.Below(kind == 2 ? 400 : 340));
        s += std::to_string(e);
    }
    if (r.Below(40) == 0) s += "x";   // not a number
    if (r.Below(60) == 0) s = "";     // an empty line
    return s;
}

// Values near the edges, written in full: halfway cases, the smallest and largest numbers, powers of ten.
void EdgeNumbers(std::string& out) {
    const char* fixed[] = {"0", "0.0", "-0", "1", "0.1", "0.5", "1e22", "1e23", "9007199254740993", "9007199254740992.5",
                           "1.7976931348623157e308", "1.7976931348623158e308", "1.7976931348623159e308", "1e309",
                           "2.2250738585072014e-308", "2.2250738585072011e-308", "2.2250738585072012e-308",
                           "4.9406564584124654e-324", "2.4703282292062328e-324", "2.4703282292062327e-324",
                           "1e-400", "1e-324", "5e-324", "123456789012345678901234567890", "18446744073709551615",
                           "18446744073709551616", "0.000000000000000000000000000001", "1e99999999", "1e-99999999",
                           ".", "e5", "1e", "1e+", "-", "+", "1.2.3", "--1", "1x"};
    for (const char* f : fixed) out += std::string(f) + "\n";
    for (int k = -330; k <= 310; ++k) out += "1e" + std::to_string(k) + "\n";
    // exact decimal expansions of the halfway points around a few doubles (2^-1074 = 5^1074 / 10^1074 and so on)
    // are produced as long digit strings by the random part; here: the decimal of 2^k for some k, which is exact
    for (int k : {-1074, -1073, -1022, -1023, 52, 53, 54, 1023}) {
        // 2^k in decimal, by repeated doubling or halving of a digit string
        std::string digits = "1";
        int point = 0;  // digits after the decimal point
        if (k >= 0) {
            for (int i = 0; i < k; ++i) {
                int carry = 0;
                for (std::size_t j = digits.size(); j-- > 0;) {
                    int d = (digits[j] - '0') * 2 + carry;
                    digits[j] = static_cast<char>('0' + d % 10);
                    carry = d / 10;
                }
                if (carry) digits.insert(digits.begin(), static_cast<char>('0' + carry));
            }
        } else {
            for (int i = 0; i < -k; ++i) {  // divide by 2: append a 0 digit (x10) then halve
                digits += '0';
                ++point;
                int rem = 0;
                for (char& c : digits) {
                    int d = rem * 10 + (c - '0');
                    c = static_cast<char>('0' + d / 2);
                    rem = d % 2;
                }
            }
        }
        // halving keeps a leading 0 digit for the whole part: digits has point + 1 digits
        std::string text = point ? digits.substr(0, 1) + "." + digits.substr(1) : digits;
        out += text + "\n";
    }
}

int Generate(const std::string& dir, std::size_t count, std::uint64_t seed, const std::string& repoList) {
    Rng r(seed);
    std::vector<std::string> repo;
    if (!repoList.empty()) {
        std::string list;
        if (!ReadFile(repoList, list)) {
            std::fprintf(stderr, "lexdump: can't read %s\n", repoList.c_str());
            return 66;
        }
        std::istringstream ls(list);
        std::string path;
        while (std::getline(ls, path)) {
            std::string text;
            if (!path.empty() && ReadFile(path, text)) repo.push_back(text);
        }
    }
    const std::size_t nPieces = sizeof kPieces / sizeof kPieces[0];
    for (std::size_t k = 0; k < count; ++k) {
        std::string src;
        std::size_t kind = r.Below(10);
        if (kind < 5) {  // pieces with random gaps
            std::size_t n = 1 + r.Below(60);
            for (std::size_t i = 0; i < n; ++i) {
                std::size_t p = r.Below(nPieces);
                if (r.Below(50) == 0) src += '\0';
                src += kPieces[p];
                std::size_t gap = r.Below(4);
                if (gap == 1) src += ' ';
                if (gap == 2) src += '\n';
            }
        } else if (kind < 7) {  // random bytes
            std::size_t n = r.Below(200);
            for (std::size_t i = 0; i < n; ++i) src += static_cast<char>(r.Below(256));
        } else if (kind < 8) {  // a long number, maybe in a range
            src = "x = " + RandomNumberText(r);
            if (r.Below(2)) src = "for (i in 0.." + std::string(1 + r.Below(400), '9') + ") {}";
            if (r.Below(3) == 0) src = std::string(1 + r.Below(400), '9') + ".5";
        } else if (!repo.empty()) {  // a repository file with a few bytes changed, cut short or both
            src = repo[r.Below(repo.size())];
            std::size_t edits = r.Below(4);
            for (std::size_t e = 0; e < edits && !src.empty(); ++e) {
                std::size_t at = r.Below(src.size());
                std::size_t what = r.Below(3);
                if (what == 0) src[at] = static_cast<char>(r.Below(256));
                else if (what == 1) src.insert(at, kPieces[r.Below(nPieces)]);
                else src.erase(at, 1 + r.Below(8));
            }
            if (r.Below(3) == 0 && !src.empty()) src.resize(r.Below(src.size()));
        } else {
            src = "\"unterminated";
        }
        std::ofstream f(dir + "/r" + std::to_string(k) + ".okay", std::ios::binary);
        f << src;
        if (!f) {
            std::fprintf(stderr, "lexdump: can't write in %s\n", dir.c_str());
            return 73;
        }
    }
    std::string numbers;
    EdgeNumbers(numbers);
    for (std::size_t k = 0; k < count; ++k) numbers += RandomNumberText(r) + "\n";
    std::ofstream f(dir + "/numbers.txt", std::ios::binary);
    f << numbers;
    return f ? 0 : 73;
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.size() >= 4 && args[0] == "--gen")
        return Generate(args[1], std::strtoull(args[2].c_str(), nullptr, 10), std::strtoull(args[3].c_str(), nullptr, 10),
                        args.size() > 4 ? args[4] : "");
    if (args.size() < 2 || (args[0] != "--raw" && args[0] != "--module" && args[0] != "--numbers")) {
        std::fprintf(stderr, "usage: lexdump --raw|--module|--numbers [--bench N] FILE... | @LIST\n");
        return 64;
    }
    const bool module = args[0] == "--module", numbers = args[0] == "--numbers";
    std::size_t first = 1;
    long rounds = 0;
    if (args[1] == "--bench" && args.size() >= 3) {
        rounds = std::strtol(args[2].c_str(), nullptr, 10);
        first = 3;
    }
    std::vector<std::string> files, texts;
    for (std::size_t i = first; i < args.size(); ++i) {
        if (args[i].size() > 1 && args[i][0] == '@') {
            std::string list;
            if (!ReadFile(args[i].substr(1), list)) {
                std::fprintf(stderr, "lexdump: can't read the list %s\n", args[i].c_str() + 1);
                return 66;
            }
            std::istringstream ls(list);
            std::string path;
            while (std::getline(ls, path))
                if (!path.empty()) files.push_back(path);
        } else {
            files.push_back(args[i]);
        }
    }
    for (const std::string& f : files) {
        std::string text;
        if (!ReadFile(f, text)) {
            std::fprintf(stderr, "lexdump: can't read %s\n", f.c_str());
            return 66;
        }
        texts.push_back(std::move(text));
    }
    std::string out;
    if (rounds > 0) {
        std::size_t tokens = 0, errors = 0;
        for (long r = 0; r < rounds; ++r) {
            tokens = errors = 0;
            for (const std::string& t : texts) {
                std::size_t n = LexOne(t, module, false, out);
                if (n == 0) ++errors;
                tokens += n;
            }
        }
        std::printf("files %zu tokens %zu errors %zu\n", texts.size(), tokens, errors);
        return 0;
    }
    for (std::size_t i = 0; i < texts.size(); ++i) {
        out += "file " + files[i] + "\n";
        if (numbers) DumpNumbers(texts[i], out);
        else LexOne(texts[i], module, true, out);
        if (out.size() > (1u << 20)) {
            std::fwrite(out.data(), 1, out.size(), stdout);
            out.clear();
        }
    }
    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
