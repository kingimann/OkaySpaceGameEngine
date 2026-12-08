#pragma once
// Numbers read from text with the C standard's rules (strtod, strtof, strtol, strtoull, atoi, atof), but by our own
// code, so every platform reads the same text as the same number. The C libraries do not agree: Microsoft's C runtime
// (the MinGW Windows build) reads "nan", "inf" and hexadecimal numbers ("0x1p-2") as 0, its `long` is 32 bits, and its
// strtoull gives other results for out-of-range text, so a game read its files differently on Windows than on Linux.
// These follow the C standard (ISO C 7.22.1.3 and 7.22.1.4) with the choices glibc makes where the standard leaves room
// (a 64-bit long; atoi is strtol's value cut to an int's low 32 bits; "nan(...)" accepts letters, digits and '_'), which
// is also what OkayScript's okay.text ReadF64Prefix / ParseF32Status and the OkayInput port's text_bytes Strtol /
// Strtoull do. Header only; nothing here looks at the locale, errno or the C library.
//
// Rounding: a number is the exact value D * 10^e (decimal) or D * 2^e (hexadecimal) with D a big integer, rounded once
// to the nearest double or float, ties to even (IEEE 754 roundTiesToEven), subnormals included. D keeps the first 800
// significant digits; a nonzero digit after them only makes the value inexact, which is enough: a halfway point between
// two doubles has at most 767 significant decimal digits. The quotient is taken by long division on big integers.
// Written from the C standard's descriptions and IEEE 754's rounding rule; our own code. (okay-cc's C library has its
// own strtod in tools/okaycc/lib/extra.c, written the same way; the engine cannot use tools/, rule 24a.)
//
// The one shared reader for C-style numbers in engine text (docs/engine/shared_code.md); first users: OkayInput's action
// text (okayinput/src/ActionSet.cpp, InputActions.cpp, InputAsset.cpp, InputHost.cpp) and recordings (InputRecorder.cpp).
// tests/test_number_parse.cpp checks it against hand-worked values and, where the C library is glibc, against strtod,
// strtof, strtol and strtoull on random text.
#include <cstddef>
#include <cstdint>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace okay::numparse {

namespace detail {

inline bool IsSpace(unsigned char c) { return c == ' ' || (c >= 9 && c <= 13); }
inline int Digit(unsigned char c) { return c >= '0' && c <= '9' ? c - '0' : -1; }
inline int HexDigit(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
// s[at..] starts with `word` (lower case) in any case.
inline bool WordAt(std::string_view s, std::size_t at, const char* word) {
    const std::size_t n = std::strlen(word);
    if (at + n > s.size()) return false;
    for (std::size_t j = 0; j < n; ++j) {
        unsigned char c = (unsigned char)s[at + j];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        if (c != (unsigned char)word[j]) return false;
    }
    return true;
}

// A non-negative big integer, 32-bit limbs, least significant first, no zero limb on top.
struct Big {
    std::vector<std::uint32_t> d;
    bool Zero() const { return d.empty(); }
    void MulAdd(std::uint32_t mul, std::uint32_t add) {
        std::uint64_t carry = add;
        for (std::uint32_t& x : d) {
            const std::uint64_t t = (std::uint64_t)x * mul + carry;
            x = (std::uint32_t)t;
            carry = t >> 32;
        }
        if (carry) d.push_back((std::uint32_t)carry);
    }
    void MulPow10(std::int64_t k) {
        for (; k >= 9; k -= 9) MulAdd(1000000000u, 0);
        for (; k > 0; --k) MulAdd(10u, 0);
    }
    void Shl(std::int64_t k) {
        if (d.empty() || k <= 0) return;
        const std::size_t words = (std::size_t)(k / 32);
        const int bits = (int)(k % 32);
        if (bits) {
            std::uint32_t carry = 0;
            for (std::uint32_t& x : d) {
                const std::uint32_t next = x >> (32 - bits);
                x = (x << bits) | carry;
                carry = next;
            }
            if (carry) d.push_back(carry);
        }
        d.insert(d.begin(), words, 0u);
    }
    void Shr1() {
        for (std::size_t i = 0; i < d.size(); ++i) d[i] = (d[i] >> 1) | (i + 1 < d.size() ? d[i + 1] << 31 : 0u);
        while (!d.empty() && d.back() == 0) d.pop_back();
    }
    std::int64_t BitLength() const {
        if (d.empty()) return 0;
        std::int64_t n = (std::int64_t)(d.size() - 1) * 32;
        for (std::uint32_t top = d.back(); top; top >>= 1) ++n;
        return n;
    }
    // this >= o: subtract it and say so.
    bool SubIfAtLeast(const Big& o) {
        if (d.size() != o.d.size()) {
            if (d.size() < o.d.size()) return false;
        } else {
            for (std::size_t i = d.size(); i-- > 0;) {
                if (d[i] != o.d[i]) {
                    if (d[i] < o.d[i]) return false;
                    break;
                }
            }
        }
        std::int64_t borrow = 0;
        for (std::size_t i = 0; i < d.size(); ++i) {
            std::int64_t t = (std::int64_t)d[i] - (i < o.d.size() ? (std::int64_t)o.d[i] : 0) - borrow;
            borrow = t < 0;
            if (t < 0) t += (std::int64_t)1 << 32;
            d[i] = (std::uint32_t)t;
        }
        while (!d.empty() && d.back() == 0) d.pop_back();
        return true;
    }
};

// The binary format a result goes to: `bits` significand bits (the leading one included), the exponent of the lowest
// subnormal's bit, and the exponent bias.
struct Format {
    int bits;
    int lowest;
    int bias;
    int expBits;
};
constexpr Format kDouble{53, -1074, 1023, 11};
constexpr Format kFloat{24, -149, 127, 8};

// num * 10^e10 * 2^e2 (num > 0; `inexact`: nonzero digits were dropped beyond num) rounded to `f`, as the bits of a
// positive number; `range` when it overflowed to infinity or is below the smallest normal number and not exact.
inline std::uint64_t RoundToBits(Big num, std::int64_t e10, std::int64_t e2, std::int64_t digits, bool inexact,
                                 const Format& f, bool& range) {
    const std::uint64_t inf = (((std::uint64_t)1 << f.expBits) - 1) << (f.bits - 1);
    range = false;
    // Far out of range at once (the big integers stay small): the value is below 10^(e10 + digits) and at least
    // 10^(e10 + digits - 1), times 2^e2; 10^400 is past any double and 10^-400 below half the smallest one.
    const std::int64_t top10 = e10 + digits;
    const std::int64_t top2 = e2 + num.BitLength();
    if ((e2 == 0 && top10 > 400) || (e10 == 0 && top2 > 1100)) { range = true; return inf; }
    if ((e2 == 0 && top10 < -400) || (e10 == 0 && top2 < -1200)) { range = true; return 0; }
    Big den;
    den.d.push_back(1);
    if (e10 >= 0) num.MulPow10(e10); else den.MulPow10(-e10);
    if (e2 >= 0) num.Shl(e2); else den.Shl(-e2);
    // q = floor(num * 2^s / den) with bits + 2 or bits + 3 bits; the value is (q + rest) * 2^-s.
    const std::int64_t s = (f.bits + 2) - (num.BitLength() - den.BitLength());
    if (s >= 0) num.Shl(s); else den.Shl(-s);
    std::uint64_t q = 0;
    const int qbits = f.bits + 3;
    den.Shl(qbits);
    for (int k = qbits; k >= 0; --k) {
        if (num.SubIfAtLeast(den)) q |= (std::uint64_t)1 << k;
        den.Shr1();
    }
    const bool sticky = !num.Zero() || inexact;
    int qlen = 0;
    for (std::uint64_t t = q; t; t >>= 1) ++qlen;
    // The kept bits: from the top down to `lsb`, but not below the lowest subnormal bit.
    std::int64_t lsb = (qlen - 1 - s) - (f.bits - 1);
    if (lsb < f.lowest) lsb = f.lowest;
    const std::int64_t drop = lsb + s;   // >= 2 for a normal result
    std::uint64_t m = 0;
    bool half = false, below = sticky;
    if (drop > 63) {
        below = below || q != 0;
    } else {
        m = q >> drop;
        half = (q >> (drop - 1)) & 1;
        below = below || (q & (((std::uint64_t)1 << (drop - 1)) - 1)) != 0;
    }
    if (half && (below || (m & 1))) ++m;
    if (m >> f.bits) { m >>= 1; ++lsb; }   // rounding carried into a new top bit
    const bool tiny = m < ((std::uint64_t)1 << (f.bits - 1));
    if (tiny) {   // a subnormal (or zero): lsb is the lowest bit here
        if (half || below) range = true;
        return m;
    }
    const std::int64_t biased = lsb + (f.bits - 1) + f.bias;
    if (biased >= ((std::int64_t)1 << f.expBits) - 1) { range = true; return inf; }
    return ((std::uint64_t)biased << (f.bits - 1)) | (m & (((std::uint64_t)1 << (f.bits - 1)) - 1));
}

// strtod's grammar and value at the start of s, to `f`. Returns the bytes used (0: no number, the bits are then 0).
inline std::size_t ReadBits(std::string_view s, const Format& f, std::uint64_t& bits, bool* rangeOut) {
    bits = 0;
    bool range = false;
    std::size_t i = 0;
    while (i < s.size() && IsSpace((unsigned char)s[i])) ++i;
    bool negative = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) { negative = s[i] == '-'; ++i; }
    const std::uint64_t sign = negative ? (std::uint64_t)1 << (f.bits + f.expBits - 1) : 0;
    const std::uint64_t expAll = (((std::uint64_t)1 << f.expBits) - 1) << (f.bits - 1);
    std::size_t end = 0;
    if (WordAt(s, i, "inf")) {
        end = WordAt(s, i + 3, "inity") ? i + 8 : i + 3;
        bits = sign | expAll;
    } else if (WordAt(s, i, "nan")) {
        end = i + 3;
        if (end < s.size() && s[end] == '(') {   // '(' n-char-sequence ')'
            std::size_t k = end + 1;
            while (k < s.size() && (Digit((unsigned char)s[k]) >= 0 || (s[k] >= 'a' && s[k] <= 'z') ||
                                    (s[k] >= 'A' && s[k] <= 'Z') || s[k] == '_')) ++k;
            if (k < s.size() && s[k] == ')') end = k + 1;
        }
        bits = sign | expAll | ((std::uint64_t)1 << (f.bits - 2));   // the quiet NaN
    } else {
        const bool hex = i + 1 < s.size() && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X') &&
                         ((i + 2 < s.size() && HexDigit((unsigned char)s[i + 2]) >= 0) ||
                          (i + 3 < s.size() && s[i + 2] == '.' && HexDigit((unsigned char)s[i + 3]) >= 0));
        const int base = hex ? 16 : 10;
        auto value = [&](std::size_t k) { return hex ? HexDigit((unsigned char)s[k]) : Digit((unsigned char)s[k]); };
        Big num;
        std::int64_t kept = 0, shift = 0;   // significant digits kept; the power of the base they are scaled by
        std::int64_t exponent = 0;          // the written exponent: of ten after 'e', of two after 'p'
        bool any = false, inexact = false;
        std::size_t k = hex ? i + 2 : i;
        const std::int64_t kMaxDigits = 800;
        for (bool point = false;; ++k) {
            if (k < s.size() && s[k] == '.' && !point) { point = true; continue; }
            if (k >= s.size() || value(k) < 0) break;
            const int dv = value(k);
            any = true;
            if (kept < kMaxDigits) {
                num.MulAdd((std::uint32_t)base, (std::uint32_t)dv);
                if (!num.Zero()) ++kept;
                if (point) --shift;
            } else {
                if (dv) inexact = true;
                if (!point) ++shift;
            }
        }
        if (!any) {   // no digit: no number (a lone "0x" never gets here: hex needs a digit)
            if (rangeOut) *rangeOut = false;
            return 0;
        }
        // The exponent: 'e' (decimal, a power of ten) or 'p' (hexadecimal, a power of two), used only with digits.
        if (k < s.size() && (hex ? (s[k] == 'p' || s[k] == 'P') : (s[k] == 'e' || s[k] == 'E'))) {
            std::size_t e = k + 1;
            bool eneg = false;
            if (e < s.size() && (s[e] == '+' || s[e] == '-')) { eneg = s[e] == '-'; ++e; }
            if (e < s.size() && Digit((unsigned char)s[e]) >= 0) {
                std::int64_t x = 0;
                for (; e < s.size() && Digit((unsigned char)s[e]) >= 0; ++e)
                    if (x < 1000000000) x = x * 10 + Digit((unsigned char)s[e]);
                exponent = eneg ? -x : x;
                k = e;
            }
        }
        end = k;
        if (!num.Zero()) {
            if (hex) bits = RoundToBits(num, 0, shift * 4 + exponent, 0, inexact, f, range);
            else bits = RoundToBits(num, shift + exponent, 0, kept, inexact, f, range);
        }
        bits |= sign;
    }
    if (rangeOut) *rangeOut = range;
    return end;
}

} // namespace detail

/// C's strtod on the start of `s`: white space, then the longest number there (decimal, hexadecimal "0x...p...",
/// "inf", "infinity", "nan", "nan(...)", any case, with a sign). Returns the bytes used, 0 when there is no number
/// (out is then 0). `range` (optional): the value overflowed to infinity, or is below the smallest normal double and
/// not exact (where strtod sets ERANGE).
inline std::size_t ReadDouble(std::string_view s, double& out, bool* range = nullptr) {
    std::uint64_t b = 0;
    const std::size_t n = detail::ReadBits(s, detail::kDouble, b, range);
    std::memcpy(&out, &b, 8);
    return n;
}
/// C's strtof: as ReadDouble, rounded once to a float (not through a double).
inline std::size_t ReadFloat(std::string_view s, float& out, bool* range = nullptr) {
    std::uint64_t b = 0;
    const std::size_t n = detail::ReadBits(s, detail::kFloat, b, range);
    const std::uint32_t b32 = (std::uint32_t)b;
    std::memcpy(&out, &b32, 4);
    return n;
}
/// C's atof: ReadDouble's value (0 when there is none).
inline double Atof(std::string_view s) {
    double v = 0;
    ReadDouble(s, v);
    return v;
}

/// C's strtol(s, &end, 10) with a 64-bit long: white space, a sign, decimal digits; out of range saturates (`range`).
/// Returns the bytes used, 0 when no digit was read (out is then 0).
inline std::size_t ReadLong(std::string_view s, std::int64_t& out, bool* range = nullptr) {
    std::size_t i = 0;
    while (i < s.size() && detail::IsSpace((unsigned char)s[i])) ++i;
    bool negative = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) { negative = s[i] == '-'; ++i; }
    const std::size_t first = i;
    std::uint64_t mag = 0;
    bool over = false;
    for (; i < s.size() && detail::Digit((unsigned char)s[i]) >= 0; ++i) {
        const std::uint64_t d = (std::uint64_t)(s[i] - '0');
        if (!over && mag > (UINT64_MAX - d) / 10) over = true;
        if (!over) mag = mag * 10 + d;
    }
    if (i == first) { out = 0; if (range) *range = false; return 0; }
    const std::uint64_t limit = negative ? (std::uint64_t)INT64_MAX + 1 : (std::uint64_t)INT64_MAX;
    const bool r = over || mag > limit;
    if (range) *range = r;
    if (r) out = negative ? INT64_MIN : INT64_MAX;
    else out = negative ? (std::int64_t)(0 - mag) : (std::int64_t)mag;
    return i;
}
/// C's strtoull(s, &end, 10): white space, a sign, decimal digits; too large is the largest value (`range`), a minus
/// wraps the magnitude. Returns the bytes used, 0 when no digit was read (out is then 0).
inline std::size_t ReadULong(std::string_view s, std::uint64_t& out, bool* range = nullptr) {
    std::size_t i = 0;
    while (i < s.size() && detail::IsSpace((unsigned char)s[i])) ++i;
    bool negative = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) { negative = s[i] == '-'; ++i; }
    const std::size_t first = i;
    std::uint64_t mag = 0;
    bool over = false;
    for (; i < s.size() && detail::Digit((unsigned char)s[i]) >= 0; ++i) {
        const std::uint64_t d = (std::uint64_t)(s[i] - '0');
        if (!over && mag > (UINT64_MAX - d) / 10) over = true;
        if (!over) mag = mag * 10 + d;
    }
    if (i == first) { out = 0; if (range) *range = false; return 0; }
    if (range) *range = over;
    out = over ? UINT64_MAX : negative ? 0 - mag : mag;
    return i;
}
/// C's atoi as glibc does it: ReadLong's value with only its low 32 bits kept (0 when there is no number).
inline int Atoi(std::string_view s) {
    std::int64_t v = 0;
    ReadLong(s, v);
    const std::uint32_t low = (std::uint32_t)(std::uint64_t)v;
    return low <= (std::uint32_t)INT32_MAX ? (int)low : (int)((std::int64_t)low - ((std::int64_t)1 << 32));
}
/// C's atol: ReadLong's value held to this platform's `long` (strtol's saturation: 64 bits on Linux, macOS and the phones,
/// 32 bits on Windows), 0 when there is no number. The text is read the same everywhere; only the width of `long` differs,
/// as the type does. Used by the community headers' row readers (okay/Platform/Friends.hpp, Messages.hpp, ...).
inline long Atol(std::string_view s) {
    std::int64_t v = 0;
    ReadLong(s, v);
    if (v > (std::int64_t)LONG_MAX) return LONG_MAX;
    if (v < (std::int64_t)LONG_MIN) return LONG_MIN;
    return (long)v;
}

/// printf's "%g" of `v`, with NaN and infinity written the same on every C runtime: "nan" or "-nan" by the sign bit and
/// "inf" or "-inf", as glibc writes them (Microsoft's and MinGW's runtimes drop the sign of a NaN). The text this file
/// reads back; finite numbers go through snprintf, which writes "%g" the same everywhere.
inline std::string GText(double v) {
    if (std::isnan(v)) return std::signbit(v) ? "-nan" : "nan";
    if (std::isinf(v)) return v < 0 ? "-inf" : "inf";
    char b[40];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

/// printf's "%.*f" of `v` (`decimals` digits after the point), with NaN and infinity written as GText writes them (a
/// NaN's sign kept, as glibc does). Finite numbers go through snprintf, which writes them exactly on every C runtime the
/// engine is built with (glibc, MinGW's own printf, Microsoft's UCRT).
inline std::string FixedText(double v, int decimals) {
    if (std::isnan(v) || std::isinf(v)) return GText(v);
    char b[400];
    std::snprintf(b, sizeof b, "%.*f", decimals, v);
    return b;
}

/// `std::istringstream in(text); in >> x` in the "C" locale, as libstdc++ does it, but by our own code, so a text reads
/// the same on every platform (the number conversion is ReadFloat, not the C runtime's strtof). Each read is the
/// stream's sentry (nothing is read once a read failed or the end was met; white space is skipped; the end fails and
/// leaves the value as it was), then the characters num_get gathers, then their value. `failed` is the stream's
/// failbit, `ended` its eofbit. OkayScript's engine.core.cxx_stream reads with the same rules. Written from the C++
/// standard's description of num_get and operator>> (and libstdc++'s documented choices: an int is read as a long and
/// then checked; an unsigned number takes a minus and wraps); our own code. Users: OkayInput's recordings, the
/// .okaynav reader (engine/src/AI/NavMesh.cpp), BtValue's vectors, the anti-cheat's spawn and transform messages
/// (engine/src/AntiCheat/AntiCheat.cpp).
struct StreamReader {
    std::string_view s;
    std::size_t pos = 0;
    bool failed = false, ended = false;

    StreamReader() = default;
    explicit StreamReader(std::string_view text) : s(text) {}
    static bool Space(unsigned char c) { return detail::IsSpace(c); }
    static bool IsDigit(unsigned char c) { return c >= '0' && c <= '9'; }
    /// The sentry: nothing is read once a read failed or the end was met; white space is skipped; the end fails.
    bool Start() {
        if (failed || ended) { failed = true; return false; }
        while (pos < s.size() && Space((unsigned char)s[pos])) ++pos;
        if (pos >= s.size()) { failed = ended = true; return false; }
        return true;
    }
    /// >> std::string: the bytes up to the next white space.
    void Word(std::string& out) {
        if (!Start()) return;
        const std::size_t a = pos;
        while (pos < s.size() && !Space((unsigned char)s[pos])) ++pos;
        if (pos >= s.size()) ended = true;
        out.assign(s.substr(a, pos - a));
    }
    /// std::getline(in, out, delim): the bytes up to the next `delim` (taken, not kept) or the end; nothing at all fails.
    void Line(std::string& out, char delim = '\n') {
        if (failed || ended) { failed = true; return; }
        const std::size_t a = pos;
        while (pos < s.size() && s[pos] != delim) ++pos;
        out.assign(s.substr(a, pos - a));
        if (pos < s.size()) { ++pos; return; }
        ended = true;
        if (pos == a) failed = true;
    }
    /// >> char: white space skipped, then one byte.
    void Char(char& out) {
        if (!Start()) return;
        out = s[pos++];
    }
    /// in.get(c): the next byte as it is (no white space skipped); fails once a read failed or the end was met, and at
    /// the end.
    bool Get(char& out) {
        if (failed || ended) { failed = true; return false; }
        if (pos >= s.size()) { failed = ended = true; return false; }
        out = s[pos++];
        return true;
    }
    /// A sign and decimal digits; `over` when the magnitude passed `limit`. Fails when no digit came.
    std::uint64_t Magnitude(std::uint64_t limit, bool& negative, bool& over) {
        negative = over = false;
        if (s[pos] == '+' || s[pos] == '-') { negative = s[pos] == '-'; ++pos; }
        std::uint64_t m = 0;
        bool any = false;
        for (; pos < s.size() && IsDigit((unsigned char)s[pos]); ++pos) {
            const std::uint64_t d = (std::uint64_t)(s[pos] - '0');
            any = true;
            if (m > limit / 10) over = true;
            else { m *= 10; if (m > limit - d) over = true; m += d; }
        }
        if (pos >= s.size()) ended = true;
        if (!any) failed = true;
        return m;
    }
    /// >> int (libstdc++ reads a long, then fails a value outside int with the nearest end; no digit gives 0).
    void Int(int& out) {
        if (!Start()) return;
        bool negative = false, over = false;
        const std::uint64_t m = Magnitude(s[pos] == '-' ? (std::uint64_t)INT64_MAX + 1 : (std::uint64_t)INT64_MAX, negative, over);
        if (failed) { out = 0; return; }
        if (over || (negative ? m > (std::uint64_t)INT32_MAX + 1 : m > (std::uint64_t)INT32_MAX)) {
            failed = true;
            out = negative ? INT32_MIN : INT32_MAX;
            return;
        }
        out = negative ? (int)(0 - (std::int64_t)m) : (int)m;
    }
    /// >> an unsigned number of at most `limit`: a minus wraps; too large is `limit` and fails; no digit gives 0.
    std::uint64_t UnsignedUpTo(std::uint64_t limit, std::uint64_t current) {
        if (!Start()) return current;
        bool negative = false, over = false;
        const std::uint64_t m = Magnitude(limit, negative, over);
        if (failed) return 0;
        if (over) { failed = true; return limit; }
        return negative ? (0 - m) & limit : m;
    }
    /// >> unsigned.
    void Unsigned(unsigned& out) { out = (unsigned)UnsignedUpTo(UINT32_MAX, out); }
    /// >> std::size_t (64 bits on every platform the engine is built for).
    void Size(std::uint64_t& out) { out = UnsignedUpTo(UINT64_MAX, out); }
    /// >> float: the characters a decimal number may use are gathered (a sign, leading zeros as one, digits, one point,
    /// one 'e' after a digit with a sign after it), then read whole as strtof would: not all of them fails with 0; a
    /// value too large for a float fails with the largest float of its sign.
    void Float(float& out) {
        if (!Start()) return;
        std::string x;
        bool end = false;
        if (s[pos] == '+' || s[pos] == '-') { x += s[pos]; if (++pos >= s.size()) end = true; }
        bool mantissa = false;
        while (!end && s[pos] == '0') {
            if (!mantissa) { x += '0'; mantissa = true; }
            if (++pos >= s.size()) end = true;
        }
        bool point = false, sci = false;
        while (!end) {
            const char c = s[pos];
            if (IsDigit((unsigned char)c)) { x += c; mantissa = true; }
            else if (c == '.' && !point && !sci) { x += '.'; point = true; }
            else if ((c == 'e' || c == 'E') && !sci && mantissa) {
                x += 'e';
                sci = true;
                if (++pos >= s.size()) { end = true; break; }
                if (s[pos] == '+' || s[pos] == '-') x += s[pos];
                else continue;
            } else break;
            if (++pos >= s.size()) end = true;
        }
        if (end) ended = true;
        float v = 0;
        bool range = false;
        if (x.empty() || ReadFloat(x, v, &range) != x.size()) {
            out = 0;
            failed = true;
        } else if (range && std::isinf(v)) {
            out = v > 0 ? 3.40282347e38f : -3.40282347e38f;
            failed = true;
        } else {
            out = v;
        }
    }
};

} // namespace okay::numparse
