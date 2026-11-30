// The lexer: keywords, number and character literals, tokens.
// Moved out of compile.cpp unchanged (docs/engine/modularization_plan.md, batch T1).
#include "compile_internal.hpp"

#include <cmath>
#include <cstring>

#include <cstdlib>

namespace okayms {
namespace compiler {
Tok keyword(const std::string& text) {
    if (text == "int") return TInt;
    if (text == "void") return TVoid;
    if (text == "char") return TChar;
    if (text == "if") return TIf;
    if (text == "else") return TElse;
    if (text == "while") return TWhile;
    if (text == "for") return TFor;
    if (text == "do") return TDo;
    if (text == "switch") return TSwitch;
    if (text == "case") return TCase;
    if (text == "default") return TDefault;
    if (text == "break") return TBreak;
    if (text == "continue") return TContinue;
    if (text == "struct" || text == "class") return TStruct;
    if (text == "union") return TUnion;
    if (text == "enum") return TEnum;
    if (text == "typedef") return TTypedef;
    if (text == "return") return TReturn;
    if (text == "unsigned") return TUnsigned;
    if (text == "signed") return TSigned;
    if (text == "long") return TLong;
    if (text == "short") return TShort;
    if (text == "__declspec") return TDeclspec;
    if (text == "sizeof") return TSizeof;
    if (text == "const") return TConst;
    if (text == "static") return TStatic;
    if (text == "goto") return TGoto;
    if (text == "float") return TFloat;
    if (text == "double") return TDouble;
    if (text == "namespace") return TNamespace;
    return TIdent;
}

// The value digits * 10^pow10 (digits: the decimal significand, most significant first, every digit kept), as the
// nearest IEEE 754 binary64 (or binary32 when single), ties to even: correctly rounded, with subnormals, and infinity
// past the largest finite value ([lex.fcon] 3: "the nearest representable value"; IEEE 754-2008 5.12.2, 4.3.1).
// Round 40: before, the significand was cut at 38 digits and scaled by tens in 128 bits (the last bit could be wrong,
// "1.00000000000000011102230246251565404236316680908203126" read as 1.0), and a value below the smallest normal number
// read as 0 (4.9e-324 was 0, 1e-310 was 0). Exact big-integer arithmetic: written from the binary64 and binary32 formats.
uint64_t ieee_from_decimal(const std::string& digits, int pow10, bool single) {
    const int keep = single ? 23 : 52;          // stored fraction bits
    const int min_exp = single ? -126 : -1022;  // exponent of the smallest normal number
    const int sub_unit = min_exp - keep;        // exponent of the smallest subnormal's bit
    const int max_biased = single ? 255 : 2047;
    const uint64_t inf = single ? 0x7F800000ull : 0x7FF0000000000000ull;
    size_t first = 0;
    while (first < digits.size() && digits[first] == '0') ++first;
    if (first == digits.size()) return 0;
    const int nd = static_cast<int>(digits.size() - first);
    if (nd + pow10 > 400) return inf;  // above 10^400, far past the largest finite value
    if (nd + pow10 < -400) return 0;   // below 10^-400, far under half the smallest subnormal
    // A big unsigned integer, little-endian 32-bit words.
    std::vector<uint32_t> big;
    auto mul_small = [&](uint32_t m, uint32_t add) {
        uint64_t carry = add;
        for (uint32_t& w : big) {
            carry += static_cast<uint64_t>(w) * m;
            w = static_cast<uint32_t>(carry);
            carry >>= 32;
        }
        if (carry != 0) big.push_back(static_cast<uint32_t>(carry));
    };
    auto bit_length = [&]() {
        while (!big.empty() && big.back() == 0) big.pop_back();
        if (big.empty()) return 0;
        int n = static_cast<int>(big.size() - 1) * 32;
        for (uint32_t top = big.back(); top != 0; top >>= 1) ++n;
        return n;
    };
    for (size_t k = first; k < digits.size(); ++k) mul_small(10, static_cast<uint32_t>(digits[k] - '0'));
    // value = big * 2^-shift (inexact: `sticky` holds whether anything below was dropped).
    int shift = 0;
    bool sticky = false;
    if (pow10 >= 0) {
        for (int k = 0; k < pow10; ++k) mul_small(10, 0);
    } else {
        // Divided by 10^-pow10 after a shift left that keeps at least 64 significant bits in the quotient:
        // floor(floor(x / 10) / 10) is floor(x / 100), so one small division at a time is exact.
        const int want = 66 + (-pow10) * 34 / 10 + 1 - bit_length();
        shift = want > 0 ? want : 0;
        if (shift > 0) {
            big.insert(big.begin(), static_cast<size_t>(shift / 32), 0u);
            const int rest = shift % 32;
            if (rest != 0) {
                uint32_t carry = 0;
                for (uint32_t& w : big) {
                    const uint32_t next = w >> (32 - rest);
                    w = (w << rest) | carry;
                    carry = next;
                }
                if (carry != 0) big.push_back(carry);
            }
        }
        for (int k = 0; k < -pow10; ++k) {
            uint64_t r = 0;
            for (size_t i = big.size(); i-- > 0;) {
                r = (r << 32) | big[i];
                big[i] = static_cast<uint32_t>(r / 10u);
                r %= 10u;
            }
            if (r != 0) sticky = true;
        }
    }
    const int len = bit_length();
    if (len == 0) return 0;
    // The value is in [2^e, 2^(e+1)) with e = len - 1 - shift. Keep keep + 1 bits for a normal number, fewer for a
    // subnormal one (its last bit is 2^sub_unit): drop `drop` low bits of big, rounding half to even.
    const int e = len - 1 - shift;
    const int drop = e >= min_exp ? len - (keep + 1) : shift + sub_unit;
    auto bit_at = [&](int i) -> int {
        if (i < 0 || i / 32 >= static_cast<int>(big.size())) return 0;
        return static_cast<int>((big[static_cast<size_t>(i / 32)] >> (i % 32)) & 1u);
    };
    uint64_t mant = 0;
    if (drop <= 0) {
        for (int i = len - 1; i >= 0; --i) mant = (mant << 1) | static_cast<uint64_t>(bit_at(i));
        mant <<= -drop;
    } else {
        for (int i = len - 1; i >= drop; --i) mant = (mant << 1) | static_cast<uint64_t>(bit_at(i));
        const int half = bit_at(drop - 1);
        bool below = sticky;
        for (int i = 0; i < drop - 1 && !below; ++i)
            if (bit_at(i) != 0) below = true;
        if (half != 0 && (below || (mant & 1u) != 0)) ++mant;
    }
    // The exponent of mant's lowest bit, then normalized to the format: a carry to keep + 2 bits moves up one.
    int unit = drop - shift;
    if (mant >> (keep + 1)) {
        mant >>= 1;
        ++unit;
    }
    if (mant < (1ull << keep)) return mant;  // subnormal (or rounded to zero); its exponent field is 0
    const int biased = unit + keep + (single ? 127 : 1023);
    if (biased >= max_biased) return inf;
    return (static_cast<uint64_t>(biased) << keep) | (mant & ((1ull << keep) - 1u));
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// i points at the character after the backslash. On success it points past the escape.
bool decode_escape(const std::string& text, size_t* i, unsigned char* out) {
    if (*i >= text.size()) return false;
    const char c = text[*i];
    if (c == 'n') *out = '\n';
    else if (c == 't') *out = '\t';
    else if (c == 'r') *out = '\r';
    else if (c == 'a') *out = 7;
    else if (c == 'b') *out = 8;
    else if (c == 'f') *out = 12;
    else if (c == 'v') *out = 11;
    else if (c >= '0' && c <= '7') {
        // An octal escape: one to three octal digits ([lex.ccon]), \0 among them.
        int value = 0;
        int count = 0;
        while (count < 3 && *i < text.size() && text[*i] >= '0' && text[*i] <= '7') {
            value = value * 8 + (text[*i] - '0');
            ++*i;
            ++count;
        }
        *out = static_cast<unsigned char>(value);
        return true;
    } else if (c == 'x') {
        ++*i;
        int value = 0;
        int count = 0;
        while (count < 2 && *i < text.size()) {
            const int digit = hex_digit(text[*i]);
            if (digit < 0) break;
            value = value * 16 + digit;
            ++*i;
            ++count;
        }
        if (count == 0) return false;
        *out = static_cast<unsigned char>(value);
        return true;
    } else *out = static_cast<unsigned char>(c);
    ++*i;
    return true;
}

std::vector<Token> lex(const std::string& text, std::string* error) {
    std::vector<Token> tokens;
    int line = 1;
    int pack = 0;  // #pragma pack in force: the preprocessor leaves the word __okay_pack_N where it changes
    for (size_t i = 0; i < text.size();) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (std::isspace(c)) {
            if (c == '\n') ++line;
            ++i;
            continue;
        }
        Token tok;
        tok.line = line;
        tok.pack = pack;
        tok.adj = c == '>' && i > 0 && text[i - 1] == '>';
        // An encoding prefix on a string literal ([lex.string]): L"..." and u"..." are UTF-16 (wchar_t is 16 bits on
        // Windows), U"..." UTF-32, u8"..." UTF-8 (the bytes as written).
        int str_prefix = 0;
        if ((c == 'L' || c == 'u' || c == 'U') && i + 1 < text.size() && text[i + 1] == '"') {
            str_prefix = c == 'U' ? 32 : 16;
            ++i;
        } else if (c == 'u' && i + 2 < text.size() && text[i + 1] == '8' && text[i + 2] == '"') {
            str_prefix = 8;
            i += 2;
        }
        // Not after a string prefix: in u"'..." i is at the '"' and the next character is the string's own (Round 33).
        const bool wide_char = str_prefix == 0 && (c == 'L' || c == 'u' || c == 'U') && i + 1 < text.size() && text[i + 1] == '\'';
        if (str_prefix == 0 && !wide_char && (std::isalpha(c) || c == '_')) {
            size_t j = i + 1;
            while (j < text.size() && (std::isalnum(static_cast<unsigned char>(text[j])) || text[j] == '_')) ++j;
            tok.text = text.substr(i, j - i);
            if (tok.text.compare(0, 12, "__okay_pack_") == 0) {
                pack = std::atoi(tok.text.c_str() + 12);
                i = j;
                continue;
            }
            tok.kind = keyword(tok.text);
            if (tok.text == "true" || tok.text == "false") {
                tok.kind = TNumber;
                tok.number = tok.text == "true" ? 1 : 0;
                tok.ity = 6;  // a bool literal: its value is an int here, its type for overloading is bool
            }
            i = j;
            tokens.push_back(tok);
            continue;
        }
        // .5 and .00074f: a floating literal may start with its point ([lex.fcon] 1, `fractional-constant`; Round 36,
        // VorbisDecoder.cpp's `.00074f * x`).
        const bool point_first = c == '.' && i + 1 < text.size() && std::isdigit(static_cast<unsigned char>(text[i + 1]));
        if (std::isdigit(c) || point_first) {
            int base = 10;
            size_t j = i;
            if (text[i] == '0' && i + 1 < text.size() && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
                base = 16;
                j = i + 2;
            } else if (text[i] == '0' && i + 1 < text.size() && (text[i + 1] == 'b' || text[i + 1] == 'B')) {
                base = 2;
                j = i + 2;
            }
            // A leading 0 followed by digits only is octal ([lex.icon]); a '.', an exponent or an f after
            // the digits makes it a decimal floating literal again.
            size_t digits_end = i;
            while (digits_end < text.size() && std::isdigit(static_cast<unsigned char>(text[digits_end]))) ++digits_end;
            const char after_digits = digits_end < text.size() ? text[digits_end] : '\0';
            if (base == 10 && text[i] == '0' && digits_end > i + 1 && after_digits != '.' && after_digits != 'e' &&
                after_digits != 'E' && after_digits != 'f' && after_digits != 'F')
                base = 8;
            uint64_t value = 0;
            bool any = false;
            while (j < text.size()) {
                const char d = text[j];
                // 50'000'000: a ' between digits only separates them ([lex.icon] 1, C++14).
                if (d == '\'' && any && j + 1 < text.size() && std::isxdigit(static_cast<unsigned char>(text[j + 1]))) {
                    ++j;
                    continue;
                }
                int digit = -1;
                if (d >= '0' && d <= '9') digit = d - '0';
                else if (base == 16 && d >= 'a' && d <= 'f') digit = d - 'a' + 10;
                else if (base == 16 && d >= 'A' && d <= 'F') digit = d - 'A' + 10;
                else break;
                if (digit >= base) break;
                any = true;
                value = value * static_cast<uint64_t>(base) + static_cast<uint64_t>(digit);
                ++j;
            }
            // Integer suffixes: u, l and ll in any order and case ([lex.icon]); i64 is the Microsoft spelling.
            bool suf_u = false;
            int suf_l = 0;
            while (j < text.size() && (text[j] == 'u' || text[j] == 'U' || text[j] == 'l' || text[j] == 'L')) {
                if (text[j] == 'u' || text[j] == 'U') suf_u = true;
                else ++suf_l;
                ++j;
            }
            if (suf_l == 0 && j + 2 < text.size() && text[j] == 'i' && text[j + 1] == '6' && text[j + 2] == '4') {
                suf_l = 2;
                j += 3;
            }
            bool real = false;
            uint64_t frac = 0;
            int frac_digits = 0;
            int exp10 = 0;
            bool exp_neg = false;
            // "2.5", and "2." with no digits after the point ([lex.fcon]: `digit-sequence .`), as in 255.f, 2.e3
            // and 1. (Round 30: "255.f" was read as 255, '.', f: a member access on a number).
            const auto bare_point = [&]() {
                if (j + 1 >= text.size()) return true;
                const char n = text[j + 1];
                if (n == '.' || n == '_') return false;
                if (std::isalpha(static_cast<unsigned char>(n)))
                    return n == 'f' || n == 'F' || n == 'e' || n == 'E';
                return true;
            };
            if (base == 10 && (any || point_first) && suf_l == 0 && !suf_u && j < text.size() && text[j] == '.' &&
                ((j + 1 < text.size() && std::isdigit(static_cast<unsigned char>(text[j + 1]))) || bare_point())) {
                real = true;
                ++j;
                while (j < text.size() && std::isdigit(static_cast<unsigned char>(text[j]))) {
                    frac = frac * 10u + static_cast<uint64_t>(text[j] - '0');
                    ++frac_digits;
                    ++j;
                }
            }
            if (base == 10 && j < text.size() && (text[j] == 'e' || text[j] == 'E')) {
                real = true;
                ++j;
                if (j < text.size() && (text[j] == '+' || text[j] == '-')) {
                    exp_neg = text[j] == '-';
                    ++j;
                }
                int e = 0;
                while (j < text.size() && std::isdigit(static_cast<unsigned char>(text[j]))) {
                    e = e * 10 + (text[j] - '0');
                    ++j;
                }
                exp10 = exp_neg ? -e : e;
            }
            // A hexadecimal floating literal (Round 44; [lex.fcon] 1, C++17: 0x1.8p3, 0x1p-762): hexadecimal digits with
            // an optional point, then p and a decimal power of two (required). The first 16 significant hexadecimal
            // digits make a 64-bit integer (a digit after them only marks the value as inexact), the host's conversion
            // of that integer to double rounds it to nearest, and ldexp applies the power. Own simplification: a value
            // that is subnormal after the power can be rounded twice (once to 53 bits, once by ldexp).
            bool hex_real = false;
            double hex_value = 0.0;
            if (base == 16 && j < text.size() && (text[j] == '.' || text[j] == 'p' || text[j] == 'P') && suf_l == 0 &&
                !suf_u) {
                uint64_t mant = 0;
                int shift = 0;  // a power of two to apply for digits that did not fit or that were after the point
                int kept = 0;
                bool sticky = false;
                bool lead = true;
                bool frac_part = false;
                size_t k = i + 2;
                for (; k < text.size(); ++k) {
                    const char d = text[k];
                    if (d == '\'') continue;
                    if (d == '.' && !frac_part) {
                        frac_part = true;
                        continue;
                    }
                    int digit = -1;
                    if (d >= '0' && d <= '9') digit = d - '0';
                    else if (d >= 'a' && d <= 'f') digit = d - 'a' + 10;
                    else if (d >= 'A' && d <= 'F') digit = d - 'A' + 10;
                    else break;
                    if (lead && digit == 0) {
                        if (frac_part) shift -= 4;
                        continue;
                    }
                    lead = false;
                    if (kept < 16) {
                        mant = (mant << 4) | static_cast<uint64_t>(digit);
                        ++kept;
                        if (frac_part) shift -= 4;
                    } else {
                        if (digit != 0) sticky = true;
                        if (!frac_part) shift += 4;
                    }
                }
                if (k < text.size() && (text[k] == 'p' || text[k] == 'P')) {
                    ++k;
                    bool neg = false;
                    if (k < text.size() && (text[k] == '+' || text[k] == '-')) {
                        neg = text[k] == '-';
                        ++k;
                    }
                    int e = 0;
                    bool edigits = false;
                    while (k < text.size() && std::isdigit(static_cast<unsigned char>(text[k]))) {
                        if (e < 100000) e = e * 10 + (text[k] - '0');
                        edigits = true;
                        ++k;
                    }
                    if (!edigits) {
                        *error = "bad number";
                        return {};
                    }
                    if (sticky) mant |= 1;  // below the 53 bits a double keeps, so it only breaks a tie
                    hex_value = std::ldexp(static_cast<double>(mant), (neg ? -e : e) + shift);
                    hex_real = true;
                    real = true;
                    j = k;
                }
            }
            bool as_float = false;
            if (j < text.size() && (text[j] == 'f' || text[j] == 'F')) {
                real = true;
                as_float = true;
                ++j;
            } else if (real && j < text.size() && (text[j] == 'l' || text[j] == 'L')) {
                // A long double literal (Round 44, 0.5L): long double is double on Microsoft's x64 (8 bytes, the same
                // representation, as its documentation of the fundamental types says).
                ++j;
            }
            if (!any && !real) {
                *error = "bad number";
                return {};
            }
            tok.kind = TNumber;
            if (hex_real) {
                tok.real = as_float ? 5 : 6;
                if (as_float) {
                    const float f = static_cast<float>(hex_value);
                    uint32_t bits = 0;
                    std::memcpy(&bits, &f, sizeof bits);
                    tok.number = bits;
                } else {
                    uint64_t bits = 0;
                    std::memcpy(&bits, &hex_value, sizeof bits);
                    tok.number = bits;
                }
            } else if (real) {
                // The significand from the literal's digits again, every one of them (Round 40; Round 34 kept 38 and
                // before that 19), and the power of ten that goes with it.
                std::string sig;
                int scale = 0;
                bool in_frac = false;
                for (size_t k = i; k < text.size(); ++k) {
                    const char c = text[k];
                    if (c == '\'') continue;
                    if (c == '.' && !in_frac) {
                        in_frac = true;
                        continue;
                    }
                    if (!std::isdigit(static_cast<unsigned char>(c))) break;
                    sig.push_back(c);
                    if (in_frac) --scale;
                }
                (void)frac;
                tok.number = ieee_from_decimal(sig, exp10 + scale, as_float);
                tok.real = as_float ? 5 : 6;
            } else {
                tok.number = value;
                // [lex.icc] with a 32-bit long: a decimal number without u goes int, long long; a
                // hexadecimal, octal or binary one goes int, unsigned int, long long, unsigned long long.
                const bool dec = base == 10;
                const bool fits_int = value <= 0x7FFFFFFFull;
                const bool fits_uint = value <= 0xFFFFFFFFull;
                const bool fits_ll = value <= 0x7FFFFFFFFFFFFFFFull;
                if (suf_l >= 2) tok.ity = suf_u ? 3 : (fits_ll ? 2 : 3);
                else if (!suf_u) tok.ity = fits_int ? 0 : (!dec && fits_uint) ? 1 : fits_ll ? 2 : 3;
                else tok.ity = fits_uint ? 1 : 3;
                tok.long_lit = suf_l == 1 && tok.ity <= 1;
            }
            i = j;
            tokens.push_back(tok);
            continue;
        }
        if (wide_char) {
            // L'x', u'x', U'x' ([lex.ccon]): one code point, given as UTF-8 in the source, as an escape, or as \u / \U /
            // \x with any number of hex digits. Own simplification: its value is an int here (wchar_t, char16_t and
            // char32_t are not types of their own in okay-ms either).
            i += 2;
            uint32_t cp = 0;
            if (i < text.size() && text[i] == '\\' && i + 1 < text.size() &&
                (text[i + 1] == 'u' || text[i + 1] == 'U' || text[i + 1] == 'x')) {
                i += 2;
                int count = 0;
                while (i < text.size() && hex_digit(text[i]) >= 0) {
                    cp = cp * 16 + static_cast<uint32_t>(hex_digit(text[i]));
                    ++i;
                    ++count;
                }
                if (count == 0) {
                    *error = "bad character escape at line " + std::to_string(line);
                    return {};
                }
            } else if (i < text.size() && text[i] == '\\') {
                ++i;
                unsigned char value = 0;
                if (!decode_escape(text, &i, &value)) {
                    *error = "bad character escape";
                    return {};
                }
                cp = value;
            } else if (i < text.size()) {
                const unsigned char b0 = static_cast<unsigned char>(text[i]);
                int more = 0;
                cp = b0;
                if (b0 >= 0xF0 && b0 < 0xF8) { cp = b0 & 0x07; more = 3; }
                else if (b0 >= 0xE0) { cp = b0 & 0x0F; more = 2; }
                else if (b0 >= 0xC0) { cp = b0 & 0x1F; more = 1; }
                ++i;
                for (int m = 0; m < more && i < text.size(); ++m, ++i) cp = (cp << 6) | (static_cast<unsigned char>(text[i]) & 0x3F);
            }
            if (i >= text.size() || text[i] != '\'') {
                *error = "unterminated character at line " + std::to_string(line);
                return {};
            }
            ++i;
            if (c != 'U') cp &= 0xFFFF;
            tok.kind = TNumber;
            tok.number = cp;
            tok.ity = 0;
            tokens.push_back(tok);
            continue;
        }
        if (c == '\'') {
            ++i;
            if (i >= text.size()) {
                *error = "unterminated character at line " + std::to_string(line);
                return {};
            }
            unsigned char value = 0;
            if (text[i] == '\\') {
                ++i;
                if (!decode_escape(text, &i, &value)) {
                    *error = "bad character escape";
                    return {};
                }
            } else {
                value = static_cast<unsigned char>(text[i]);
                ++i;
            }
            if (i >= text.size() || text[i] != '\'') {
                *error = "unterminated character at line " + std::to_string(line);
                return {};
            }
            ++i;
            tok.kind = TNumber;
            tok.number = value;
            tok.ity = 5;  // a character literal: its value is an int here, its type for overloading is char
            tokens.push_back(tok);
            continue;
        }
        if (c == '"' || str_prefix != 0) {
            std::string value;
            ++i;
            while (i < text.size() && text[i] != '"') {
                if (text[i] == '\\' && i + 1 < text.size() && (text[i + 1] == 'u' || text[i + 1] == 'U')) {
                    // \uXXXX and \UXXXXXXXX ([lex.charset] universal-character-name): the code point, written as UTF-8
                    // (a wide literal is re-encoded below).
                    const size_t digits = text[i + 1] == 'u' ? 4 : 8;
                    uint32_t cp = 0;
                    size_t k = i + 2;
                    for (size_t d = 0; d < digits; ++d, ++k) {
                        const int h = k < text.size() ? hex_digit(text[k]) : -1;
                        if (h < 0) {
                            *error = "bad universal character name at line " + std::to_string(line);
                            return {};
                        }
                        cp = cp * 16 + static_cast<uint32_t>(h);
                    }
                    i = k;
                    if (cp < 0x80) {
                        value.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800) {
                        value.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        value.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else if (cp < 0x10000) {
                        value.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        value.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        value.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        value.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                        value.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                        value.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        value.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    continue;
                }
                if (text[i] == '\\') {
                    ++i;
                    unsigned char escaped = 0;
                    if (!decode_escape(text, &i, &escaped)) {
                        *error = "bad string escape";
                        return {};
                    }
                    value.push_back(static_cast<char>(escaped));
                } else {
                    value.push_back(text[i]);
                    ++i;
                }
            }
            if (i >= text.size()) {
                *error = "unterminated string";
                return {};
            }
            ++i;
            tok.kind = TString;
            if (str_prefix == 16 || str_prefix == 32) {
                // The text is read as UTF-8 and written again as UTF-16 (surrogate pairs above U+FFFF) or UTF-32, little
                // endian, without the terminating zero (the code generator adds one zero byte; the parser one more
                // unit). A byte that does not start a UTF-8 sequence stands for itself.
                std::string units;
                auto put = [&](uint32_t u, int bytes) {
                    for (int k = 0; k < bytes; ++k) units.push_back(static_cast<char>((u >> (8 * k)) & 0xFF));
                };
                for (size_t k = 0; k < value.size();) {
                    const unsigned char b0 = static_cast<unsigned char>(value[k]);
                    uint32_t cp = b0;
                    int more = 0;
                    if (b0 >= 0xF0 && b0 < 0xF8) { cp = b0 & 0x07; more = 3; }
                    else if (b0 >= 0xE0) { cp = b0 & 0x0F; more = 2; }
                    else if (b0 >= 0xC0) { cp = b0 & 0x1F; more = 1; }
                    if (more > 0 && k + static_cast<size_t>(more) < value.size()) {
                        for (int m = 1; m <= more; ++m) cp = (cp << 6) | (static_cast<unsigned char>(value[k + static_cast<size_t>(m)]) & 0x3F);
                        k += static_cast<size_t>(more) + 1;
                    } else {
                        cp = b0;
                        k += 1;
                    }
                    if (str_prefix == 32) {
                        put(cp, 4);
                    } else if (cp >= 0x10000) {
                        cp -= 0x10000;
                        put(0xD800 + (cp >> 10), 2);
                        put(0xDC00 + (cp & 0x3FF), 2);
                    } else {
                        put(cp, 2);
                    }
                }
                value = units;
            }
            tok.text = value;
            tok.ity = str_prefix == 8 ? 0 : str_prefix;
            if (i < text.size() && (text[i] == '_' || std::isalpha(static_cast<unsigned char>(text[i]))) && str_prefix == 0) {
                // A user-defined string literal ([lex.ext] 5): "text"_x is the call operator""_x("text", 4); and in
                // `operator""_x` the literal operator's name. Both become the function name __okay_udl_x here (own
                // name; Microsoft decorates the literal operator as ??__K_x).
                size_t e = i;
                while (e < text.size() && (text[e] == '_' || std::isalnum(static_cast<unsigned char>(text[e])))) ++e;
                const std::string suffix = text.substr(i, e - i);
                i = e;
                if (!tokens.empty() && tokens.back().kind == TIdent && tokens.back().text == "operator" && value.empty()) {
                    tokens.back().text = "__okay_udl" + suffix;
                    continue;
                }
                Token name = tok;
                name.kind = TIdent;
                name.text = "__okay_udl" + suffix;
                name.ity = 0;
                tokens.push_back(name);
                Token punct = tok;
                punct.text.clear();
                punct.ity = 0;
                punct.kind = TLParen;
                tokens.push_back(punct);
                tokens.push_back(tok);
                punct.kind = TComma;
                tokens.push_back(punct);
                Token len = punct;
                len.kind = TNumber;
                len.number = value.size();
                tokens.push_back(len);
                punct.kind = TRParen;
                tokens.push_back(punct);
                continue;
            }
            if (!tokens.empty() && tokens.back().kind == TString) {
                // Adjacent string literals are one literal ([lex.string] 7, translation phase 6), also across lines. A
                // plain part next to a wide one takes the wide encoding (its bytes are taken as code points).
                Token& prev = tokens.back();
                auto widen = [](const std::string& narrow, int width) {
                    std::string units;
                    for (unsigned char ch : narrow)
                        for (int b = 0; b < width / 8; ++b) units.push_back(b == 0 ? static_cast<char>(ch) : '\0');
                    return units;
                };
                if (prev.ity == 0 && tok.ity != 0) {
                    prev.text = widen(prev.text, tok.ity);
                    prev.ity = tok.ity;
                } else if (prev.ity != 0 && tok.ity == 0) {
                    tok.text = widen(tok.text, prev.ity);
                }
                prev.text += tok.text;
                continue;
            }
            tokens.push_back(tok);
            continue;
        }
        auto two = [&](char n, Tok k) {
            if (i + 1 < text.size() && text[i + 1] == n) {
                tok.kind = k;
                i += 2;
                tokens.push_back(tok);
                return true;
            }
            return false;
        };
        if (c == '-' && i + 1 < text.size() && text[i + 1] == '>') {
            tok.kind = TArrow;
            i += 2;
            tokens.push_back(tok);
            continue;
        }
        if (c == '.' && i + 2 < text.size() && text[i + 1] == '.' && text[i + 2] == '.') {
            tok.kind = TEllipsis;
            i += 3;
            tokens.push_back(tok);
            continue;
        }
        if (c == '+' && two('+', TPlusPlus)) continue;
        if (c == '+' && two('=', TPlusEq)) continue;
        if (c == '-' && two('-', TMinusMinus)) continue;
        if (c == '-' && two('=', TMinusEq)) continue;
        if (c == '*' && two('=', TStarEq)) continue;
        if (c == '/' && two('=', TSlashEq)) continue;
        if (c == '%' && two('=', TPercentEq)) continue;
        if (c == '=' && two('=', TEq)) continue;
        if (c == '!' && two('=', TNe)) continue;
        if (c == '<' && two('=', TLe)) continue;
        if (c == '>' && two('=', TGe)) continue;
        if (c == '&' && two('&', TAndAnd)) continue;
        if (c == '|' && two('|', TOrOr)) continue;
        if (c == '<' && i + 2 < text.size() && text[i + 1] == '<' && text[i + 2] == '=') {
            tok.kind = TShlEq;
            i += 3;
            tokens.push_back(tok);
            continue;
        }
        if (c == '<' && two('<', TShl)) continue;
        if (c == '&' && two('=', TAndEq)) continue;
        if (c == '|' && two('=', TOrEq)) continue;
        if (c == '^' && two('=', TXorEq)) continue;
        tok.kind = TEnd;
        if (c == '(') tok.kind = TLParen;
        else if (c == ')') tok.kind = TRParen;
        else if (c == '{') tok.kind = TLBrace;
        else if (c == '}') tok.kind = TRBrace;
        else if (c == ';') tok.kind = TSemi;
        else if (c == ',') tok.kind = TComma;
        else if (c == '*') tok.kind = TStar;
        else if (c == '&') tok.kind = TAmp;
        else if (c == '+') tok.kind = TPlus;
        else if (c == '-') tok.kind = TMinus;
        else if (c == '/') tok.kind = TSlash;
        else if (c == '%') tok.kind = TPercent;
        else if (c == '=') tok.kind = TAssign;
        else if (c == '?') tok.kind = TQuestion;
        else if (c == '<') tok.kind = TLt;
        else if (c == '>') tok.kind = TGt;
        else if (c == '!') tok.kind = TNot;
        else if (c == '~') tok.kind = TTilde;
        else if (c == '|') tok.kind = TPipe;
        else if (c == '^') tok.kind = TCaret;
        else if (c == '[') tok.kind = TLBrack;
        else if (c == ']') tok.kind = TRBrack;
        else if (c == '.') tok.kind = TDot;
        else if (c == ':' && i + 1 < text.size() && text[i + 1] == ':') {
            tok.kind = TColonColon;
            i += 2;
            tokens.push_back(tok);
            continue;
        } else if (c == ':') tok.kind = TColon;
        else {
            *error = std::string("unexpected character '") + static_cast<char>(c) + "' at line " + std::to_string(line);
            return {};
        }
        ++i;
        tokens.push_back(tok);
    }
    Token end_token;
    end_token.line = line;
    tokens.push_back(end_token);
    return tokens;
}

bool is_assign_op(Tok op) {
    return op == TAssign || op == TPlusEq || op == TMinusEq || op == TStarEq || op == TSlashEq || op == TPercentEq ||
           op == TAndEq || op == TOrEq || op == TXorEq || op == TShlEq || op == TShrEq;
}
bool is_compound_op(Tok op) { return op != TAssign && is_assign_op(op); }


}  // namespace compiler
}  // namespace okayms
