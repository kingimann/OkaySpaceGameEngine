// okay-winrun's printf formatter for msvcrt (msvcrt.hpp says how the C runtime files were written).
//
// Written from Microsoft's "Format specification syntax: printf and wprintf functions" (flags, width, precision, the
// size prefixes h, l, ll, w, I, I32, I64, z, j, t, L, and the conversions) and the C standard's description of each
// conversion. Details the documentation leaves open were found by running a test program under Wine and comparing
// (tools/okayms/tests/test_winrun_crt.cpp): exponents have at least three digits ("1e+006"); floating-point values
// print with their exact decimal digits, rounded half away from zero; infinity and NaN print as the old Microsoft forms
// "1.#INF", "1.#QNAN", "-1.#IND" and are then cut or padded to the precision like digits (so "%.2f" of infinity is
// "1.#J"); "%p" is 16 upper-case hex digits; "%hh" is the same as no prefix; "%a" gives 13 hex digits.
// One deliberate difference from Wine: "%n" is refused (its pointer is skipped and nothing is stored), as Microsoft's
// current C runtime does by default; writing through a format string is a classic attack.
//
// The arguments come from a Microsoft x64 va_list: each argument is one 8-byte slot (a double's bits in the slot, a
// larger value by address), as Microsoft's "x64 calling convention" describes for variadic functions.
// The decimal digits of a double are computed exactly with a small big-number of our own (double = mantissa * 2^e).
#include "msvcrt.hpp"
#include "text.hpp"

#include <cstring>
#include <vector>

namespace okaywinrun {
namespace crt {
namespace {

struct Args {
    const char* p;
    uint64_t Next() {
        uint64_t v;
        std::memcpy(&v, p, 8);
        p += 8;
        return v;
    }
    double NextDouble() {
        const uint64_t bits = Next();
        double d;
        std::memcpy(&d, &bits, 8);
        return d;
    }
};

enum class Size { Default, Short, Long32, Long64, Wide, Narrow };

struct Spec {
    bool left = false, plus = false, space = false, alt = false, zero = false;
    int width = -1, precision = -1;
    Size size = Size::Default;
    char conv = 0;
};

// ---- exact decimal digits of a finite double ----

// value = 0.D * 10^point, D without leading zeros (empty for zero).
struct Decimal {
    std::string digits;
    int point = 0;
};

// Little-endian base-2^32 big integer, only what the conversion needs.
using Big = std::vector<uint32_t>;

void ShiftLeft(Big& b, int bits) {
    const int words = bits / 32, rest = bits % 32;
    if (rest) {
        uint32_t carry = 0;
        for (uint32_t& w : b) {
            const uint32_t next = w >> (32 - rest);
            w = (w << rest) | carry;
            carry = next;
        }
        if (carry) b.push_back(carry);
    }
    b.insert(b.begin(), static_cast<size_t>(words), 0u);
}

bool IsZero(const Big& b) {
    for (uint32_t w : b) if (w) return false;
    return true;
}

// Divides by 10^9 in place; returns the remainder.
uint32_t DivBillion(Big& b) {
    uint64_t rem = 0;
    for (size_t i = b.size(); i-- > 0;) {
        const uint64_t cur = (rem << 32) | b[i];
        b[i] = static_cast<uint32_t>(cur / 1000000000u);
        rem = cur % 1000000000u;
    }
    while (!b.empty() && b.back() == 0) b.pop_back();
    return static_cast<uint32_t>(rem);
}

std::string BigToDecimal(Big b) {
    std::vector<uint32_t> groups;
    while (!IsZero(b)) groups.push_back(DivBillion(b));
    std::string s;
    for (size_t i = groups.size(); i-- > 0;) {
        char buf[12];
        int n = 0;
        uint32_t g = groups[i];
        do { buf[n++] = static_cast<char>('0' + g % 10); g /= 10; } while (g);
        if (i + 1 != groups.size()) while (n < 9) buf[n++] = '0';
        while (n) s += buf[--n];
    }
    return s;
}

Decimal ExactDigits(double x) {
    uint64_t bits;
    std::memcpy(&bits, &x, 8);
    const int biased = static_cast<int>((bits >> 52) & 0x7FF);
    uint64_t mant = bits & ((1ull << 52) - 1);
    int e2;
    if (biased == 0) e2 = -1074;
    else { mant |= 1ull << 52; e2 = biased - 1075; }
    Decimal d;
    if (mant == 0) return d;
    std::string intDigits, fracDigits;
    if (e2 >= 0) {
        Big b{static_cast<uint32_t>(mant), static_cast<uint32_t>(mant >> 32)};
        ShiftLeft(b, e2);
        intDigits = BigToDecimal(b);
    } else {
        const int k = -e2;
        const uint64_t intPart = k >= 64 ? 0 : mant >> k;
        if (intPart) intDigits = BigToDecimal(Big{static_cast<uint32_t>(intPart), static_cast<uint32_t>(intPart >> 32)});
        // The fraction as a big integer over 2^k; each digit is what reaches bit k after multiplying by ten.
        const uint64_t fracBits = k >= 64 ? mant : mant & ((1ull << k) - 1);
        Big f{static_cast<uint32_t>(fracBits), static_cast<uint32_t>(fracBits >> 32)};
        f.resize(static_cast<size_t>(k / 32 + 2), 0u);
        const size_t topWord = static_cast<size_t>(k / 32);
        const int topBit = k % 32;
        while (!IsZero(f)) {
            uint64_t carry = 0;
            for (uint32_t& w : f) {
                const uint64_t cur = static_cast<uint64_t>(w) * 10 + carry;
                w = static_cast<uint32_t>(cur);
                carry = cur >> 32;
            }
            // Bits at and above k form the digit (at most 9, so they fit in the word holding bit k and the next).
            uint64_t high = (static_cast<uint64_t>(f[topWord + 1]) << 32) | f[topWord];
            const uint64_t digit = high >> topBit;
            high &= (topBit ? ((1ull << topBit) - 1) : 0);
            f[topWord] = static_cast<uint32_t>(high);
            f[topWord + 1] = 0;
            fracDigits += static_cast<char>('0' + digit);
        }
    }
    d.digits = intDigits + fracDigits;
    d.point = static_cast<int>(intDigits.size());
    size_t lead = 0;
    while (lead < d.digits.size() && d.digits[lead] == '0') ++lead;
    d.digits.erase(0, lead);
    d.point -= static_cast<int>(lead);
    while (!d.digits.empty() && d.digits.back() == '0') d.digits.pop_back();
    if (d.digits.empty()) d.point = 0;
    return d;
}

// Keeps the first `keep` digits, rounding half away from zero on the next one (digits compare as characters, so the
// "1#INF" forms round the way Microsoft's runtime always has). May add a digit in front (point moves).
void RoundTo(Decimal& d, int keep) {
    if (keep < 0) { d.digits.clear(); return; }
    if (static_cast<size_t>(keep) >= d.digits.size()) return;
    const bool up = d.digits[static_cast<size_t>(keep)] >= '5';
    d.digits.resize(static_cast<size_t>(keep));
    if (!up) return;
    for (size_t i = d.digits.size(); i-- > 0;) {
        if (d.digits[i] != '9') { ++d.digits[i]; return; }
        d.digits[i] = '0';
    }
    d.digits.insert(d.digits.begin(), '1');
    ++d.point;
}

char DigitAt(const Decimal& d, int i) {
    return (i >= 0 && static_cast<size_t>(i) < d.digits.size()) ? d.digits[static_cast<size_t>(i)] : '0';
}

// "ddd.fff" with `precision` fraction digits from an already rounded value.
std::string FixedBody(const Decimal& d, int precision, bool alt) {
    std::string s;
    if (d.point <= 0 || d.digits.empty()) s = "0";
    else for (int i = 0; i < d.point; ++i) s += DigitAt(d, i);
    if (precision > 0 || alt) s += '.';
    for (int i = 0; i < precision; ++i) s += DigitAt(d, d.point + i);
    return s;
}

std::string ExpBody(const Decimal& d, int precision, bool alt, char e) {
    std::string s(1, DigitAt(d, 0));
    if (precision > 0 || alt) s += '.';
    for (int i = 1; i <= precision; ++i) s += DigitAt(d, i);
    int exp = d.digits.empty() ? 0 : d.point - 1;
    s += e;
    s += exp < 0 ? '-' : '+';
    if (exp < 0) exp = -exp;
    std::string num = std::to_string(exp);
    while (num.size() < 3) num.insert(num.begin(), '0');
    return s + num;
}

void StripZeros(std::string& s) {
    const size_t dot = s.find('.');
    if (dot == std::string::npos) return;
    size_t end = s.size();
    while (end > dot + 1 && s[end - 1] == '0') --end;
    if (end == dot + 1) end = dot;
    s.erase(end);
}

// The digits of %f / %e / %g (no sign), for a finite value or one of the special forms.
std::string FloatBody(const Spec& sp, Decimal d) {
    const bool upper = sp.conv == 'E' || sp.conv == 'G';
    const char conv = static_cast<char>(sp.conv | 0x20);
    int precision = sp.precision < 0 ? 6 : sp.precision;
    if (conv == 'f') {
        RoundTo(d, d.point + precision);
        return FixedBody(d, precision, sp.alt);
    }
    if (conv == 'e') {
        RoundTo(d, precision + 1);
        return ExpBody(d, precision, sp.alt, upper ? 'E' : 'e');
    }
    if (precision == 0) precision = 1;  // %g
    Decimal r = d;
    RoundTo(r, precision);
    const int exp = r.digits.empty() ? 0 : r.point - 1;
    std::string s;
    if (exp < precision && exp >= -4) {
        Decimal f = d;
        RoundTo(f, f.point + precision - 1 - exp);
        s = FixedBody(f, precision - 1 - exp, sp.alt);
    } else {
        s = ExpBody(r, precision - 1, sp.alt, upper ? 'E' : 'e');
    }
    if (!sp.alt) {
        const size_t e = s.find_first_of("eE");
        if (e == std::string::npos) StripZeros(s);
        else { std::string head = s.substr(0, e); StripZeros(head); s = head + s.substr(e); }
    }
    return s;
}

// %a: 1.hhhh...p+e with 13 hex digits (or `precision`, rounded half up).
std::string HexFloatBody(const Spec& sp, uint64_t bits) {
    const bool upper = sp.conv == 'A';
    const char* hex = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    const int biased = static_cast<int>((bits >> 52) & 0x7FF);
    uint64_t mant = bits & ((1ull << 52) - 1);
    int lead = biased ? 1 : 0;
    int exp = biased ? biased - 1023 : (mant ? -1022 : 0);
    int digits = sp.precision < 0 ? 13 : sp.precision;
    if (digits < 13) {
        const int drop = (13 - digits) * 4;
        const uint64_t half = 1ull << (drop - 1);
        const uint64_t rest = mant & ((1ull << drop) - 1);
        mant >>= drop;
        if (rest >= half) {
            ++mant;
            if (mant >> (digits * 4)) { mant = 0; ++lead; }
        }
        mant <<= drop;
    }
    std::string s = upper ? "0X" : "0x";
    s += static_cast<char>('0' + lead);
    if (digits > 0 || sp.alt) s += '.';
    for (int i = 0; i < digits; ++i) s += i < 13 ? hex[(mant >> (48 - 4 * i)) & 0xF] : '0';
    s += upper ? 'P' : 'p';
    s += exp < 0 ? '-' : '+';
    s += std::to_string(exp < 0 ? -exp : exp);
    return s;
}

// A wide character as the runtime's "C" locale writes it: one byte when below 256, else '?'.
char NarrowOf(uint16_t w) { return w < 256 ? static_cast<char>(w) : '?'; }

class Formatter {
public:
    Formatter(Sink& out, Args args, bool wideMode) : out_(out), args_(args), wideMode_(wideMode) {}

    int Run(const char* f) {
        while (*f) {
            if (*f != '%') {
                const char* start = f;
                while (*f && *f != '%') ++f;
                Emit(start, static_cast<size_t>(f - start));
                continue;
            }
            ++f;
            Spec sp;
            f = ParseSpec(f, sp);
            if (!sp.conv) break;
            Convert(sp);
        }
        return count_;
    }

private:
    Sink& out_;
    Args args_;
    bool wideMode_;  // wprintf: %s and %c are wide unless h; the output is UTF-8 that the caller turns into UTF-16
    int count_ = 0;

    void Emit(const char* s, size_t n) {
        if (n) out_.Put(s, n);
        count_ += static_cast<int>(n);
    }
    void Emit(const std::string& s) { Emit(s.data(), s.size()); }
    void Repeat(char c, int n) {
        for (; n > 0; --n) Emit(&c, 1);
    }

    int StarArg() { return static_cast<int>(static_cast<uint32_t>(args_.Next())); }

    const char* ParseSpec(const char* f, Spec& sp) {
        for (;; ++f) {
            if (*f == '-') sp.left = true;
            else if (*f == '+') sp.plus = true;
            else if (*f == ' ') sp.space = true;
            else if (*f == '#') sp.alt = true;
            else if (*f == '0') sp.zero = true;
            else break;
        }
        if (*f == '*') {
            sp.width = StarArg();
            if (sp.width < 0) { sp.left = true; sp.width = -sp.width; }
            ++f;
        } else if (*f >= '0' && *f <= '9') {
            sp.width = 0;
            while (*f >= '0' && *f <= '9') sp.width = sp.width * 10 + (*f++ - '0');
        }
        if (*f == '.') {
            ++f;
            sp.precision = 0;
            if (*f == '*') {
                sp.precision = StarArg();
                if (sp.precision < 0) sp.precision = -1;
                ++f;
            } else {
                while (*f >= '0' && *f <= '9') sp.precision = sp.precision * 10 + (*f++ - '0');
            }
        }
        for (bool more = true; more;) {
            switch (*f) {
                case 'h': sp.size = (f[1] == 'h') ? Size::Default : Size::Short; f += (f[1] == 'h') ? 2 : 1; break;
                case 'l':
                    if (f[1] == 'l') { sp.size = Size::Long64; f += 2; }
                    else { sp.size = Size::Long32; ++f; }
                    break;
                case 'w': sp.size = Size::Wide; ++f; break;
                case 'L': case 'z': case 'j': case 't': case 'q': sp.size = Size::Long64; ++f; break;
                case 'I':
                    if (f[1] == '6' && f[2] == '4') { sp.size = Size::Long64; f += 3; }
                    else if (f[1] == '3' && f[2] == '2') { sp.size = Size::Long32; f += 3; }
                    else { sp.size = Size::Long64; ++f; }  // pointer-sized: 64 bits on x64
                    break;
                default: more = false;
            }
        }
        sp.conv = *f;
        return *f ? f + 1 : f;
    }

    // Pads `body` (after `prefix`: a sign or 0x) to the width; zeros go between them when asked for.
    void Field(const Spec& sp, const std::string& prefix, const std::string& body, bool zeroPad) {
        const int len = static_cast<int>(prefix.size() + body.size());
        const int pad = sp.width > len ? sp.width - len : 0;
        if (sp.left) { Emit(prefix); Emit(body); Repeat(' ', pad); return; }
        if (zeroPad) { Emit(prefix); Repeat('0', pad); Emit(body); return; }
        Repeat(' ', pad);
        Emit(prefix);
        Emit(body);
    }

    void Integer(const Spec& sp) {
        const uint64_t raw = args_.Next();
        const char c = sp.conv;
        const bool isSigned = c == 'd' || c == 'i';
        uint64_t mag;
        bool negative = false;
        if (sp.size == Size::Long64 || c == 'p') {  // a pointer is 64 bits whatever the prefix
            mag = raw;
            if (isSigned && static_cast<int64_t>(raw) < 0) { negative = true; mag = 0 - raw; }
        } else if (sp.size == Size::Short) {
            const uint16_t v = static_cast<uint16_t>(raw);
            mag = v;
            if (isSigned && static_cast<int16_t>(v) < 0) { negative = true; mag = static_cast<uint64_t>(-static_cast<int64_t>(static_cast<int16_t>(v))); }
        } else {
            const uint32_t v = static_cast<uint32_t>(raw);
            mag = v;
            if (isSigned && static_cast<int32_t>(v) < 0) { negative = true; mag = static_cast<uint64_t>(-static_cast<int64_t>(static_cast<int32_t>(v))); }
        }
        const unsigned base = (c == 'o') ? 8 : (c == 'x' || c == 'X' || c == 'p') ? 16 : 10;
        const char* digitsOf = (c == 'x') ? "0123456789abcdef" : "0123456789ABCDEF";
        std::string body;
        for (uint64_t v = mag; v; v /= base) body.insert(body.begin(), digitsOf[v % base]);
        int precision = sp.precision;
        if (c == 'p') precision = 16;
        if (precision < 0) precision = 1;
        while (static_cast<int>(body.size()) < precision) body.insert(body.begin(), '0');
        std::string prefix;
        if (isSigned) prefix = negative ? "-" : sp.plus ? "+" : sp.space ? " " : "";
        if (sp.alt && mag != 0 && (c == 'x' || c == 'X')) prefix = (c == 'x') ? "0x" : "0X";
        if (sp.alt && c == 'o' && (body.empty() || body[0] != '0')) body.insert(body.begin(), '0');
        Field(sp, prefix, body, sp.zero && !sp.left && sp.precision < 0);
    }

    void Float(const Spec& sp) {
        const uint64_t bits = args_.Next();
        double x;
        std::memcpy(&x, &bits, 8);
        const bool negative = (bits >> 63) != 0;
        const int biased = static_cast<int>((bits >> 52) & 0x7FF);
        const uint64_t mant = bits & ((1ull << 52) - 1);
        std::string body;
        if (biased == 0x7FF) {
            Decimal special;
            if (mant == 0) special.digits = "1#INF";
            else if (negative && mant == (1ull << 51)) special.digits = "1#IND";
            else if (mant & (1ull << 51)) special.digits = "1#QNAN";
            else special.digits = "1#SNAN";
            special.point = 1;
            Spec fixed = sp;
            if ((sp.conv | 0x20) == 'a') fixed.conv = 'e';
            body = FloatBody(fixed, special);
        } else if ((sp.conv | 0x20) == 'a') {
            body = HexFloatBody(sp, bits);
        } else {
            body = FloatBody(sp, ExactDigits(negative ? -x : x));
        }
        const std::string prefix = negative ? "-" : sp.plus ? "+" : sp.space ? " " : "";
        Field(sp, prefix, body, sp.zero && !sp.left);
    }

    // wprintf's text: padded by UTF-16 units, written as UTF-8. A narrow string's bytes are the wide characters of the
    // same numbers (the "C" locale).
    void WideField(const Spec& sp, const std::u16string& u) {
        const int pad = sp.width > static_cast<int>(u.size()) ? sp.width - static_cast<int>(u.size()) : 0;
        if (!sp.left) Repeat(' ', pad);
        Emit(Utf16ToUtf8(u.data(), static_cast<long>(u.size())));
        if (sp.left) Repeat(' ', pad);
    }

    void WideText(const Spec& sp, bool wide) {
        const uint64_t addr = args_.Next();
        std::u16string u;
        if (!addr) u = u"(null)";
        else if (wide) for (const char16_t* w = reinterpret_cast<const char16_t*>(addr); *w; ++w) u += *w;
        else for (const char* n = reinterpret_cast<const char*>(addr); *n; ++n) u += static_cast<char16_t>(static_cast<unsigned char>(*n));
        if (sp.precision >= 0 && u.size() > static_cast<size_t>(sp.precision)) u.resize(static_cast<size_t>(sp.precision));
        WideField(sp, u);
    }

    void Text(const Spec& sp, bool wide) {
        if (wideMode_) { WideText(sp, wide); return; }
        const uint64_t addr = args_.Next();
        std::string s;
        if (!addr) {
            s = "(null)";
        } else if (wide) {
            const auto* w = reinterpret_cast<const uint16_t*>(addr);
            for (size_t i = 0; w[i] && (sp.precision < 0 || static_cast<int>(i) < sp.precision); ++i) s += NarrowOf(w[i]);
        } else {
            const char* n = reinterpret_cast<const char*>(addr);
            const size_t len = sp.precision < 0 ? std::strlen(n) : strnlen(n, static_cast<size_t>(sp.precision));
            s.assign(n, len);
        }
        if (sp.precision >= 0 && s.size() > static_cast<size_t>(sp.precision)) s.resize(static_cast<size_t>(sp.precision));
        Field(sp, "", s, false);
    }

    void Convert(const Spec& sp) {
        switch (sp.conv) {
            case 'd': case 'i': case 'u': case 'o': case 'x': case 'X': case 'p':
                Integer(sp);
                return;
            case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
                Float(sp);
                return;
            case 's':
                Text(sp, wideMode_ ? sp.size != Size::Short : (sp.size == Size::Long32 || sp.size == Size::Wide));
                return;
            case 'S':
                Text(sp, wideMode_ ? (sp.size == Size::Long32 || sp.size == Size::Wide) : sp.size != Size::Short);
                return;
            case 'c': case 'C': {
                const uint64_t v = args_.Next();
                const bool longSize = sp.size == Size::Long32 || sp.size == Size::Wide;
                const bool wide = (sp.conv == 'C') == wideMode_ ? longSize : sp.size != Size::Short;
                if (wideMode_) {
                    WideField(sp, std::u16string(1, wide ? static_cast<char16_t>(v) : static_cast<char16_t>(static_cast<unsigned char>(v))));
                    return;
                }
                const char ch = wide ? NarrowOf(static_cast<uint16_t>(v)) : static_cast<char>(v);
                Field(sp, "", std::string(1, ch), false);
                return;
            }
            case 'n':
                args_.Next();  // refused: see the file header
                return;
            case '%':
                if (sp.width < 0 && !sp.left && !sp.zero && !sp.plus && !sp.space && !sp.alt) Emit("%", 1);
                return;
            default:
                Emit(&sp.conv, 1);
        }
    }
};

}  // namespace

int FormatMs(Sink& out, const char* format, const char* args) {
    if (!format) return -1;
    Formatter f(out, Args{args}, false);
    return f.Run(format);
}

bool FormatMsWide(std::u16string& out, const char16_t* format, const char* args) {
    if (!format) return false;
    struct Collect : Sink {
        std::string text;
        void Put(const char* p, size_t n) override { text.append(p, n); }
    } sink;
    Formatter f(sink, Args{args}, true);
    f.Run(Utf16ToUtf8(format).c_str());
    out = Utf8ToUtf16(sink.text);
    return true;
}

}  // namespace crt
}  // namespace okaywinrun
