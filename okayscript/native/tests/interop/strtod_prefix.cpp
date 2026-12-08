// okay.text's ReadF64Prefix (strtod_prefix.okay, design note 94) against the C library's strtod: the value (its bits; a
// NaN only as a NaN with its sign), how many bytes were used (strtod's end pointer), and errno ERANGE. Then (design note
// 113) ReadF32Prefix against strtof on the same kinds of text (with hex exponents near a float's range), and
// ReadI64Prefix and ReadU64Prefix against strtoll and strtoull (glibc follows C23 here: `0b` marks base 2): bases 0,
// 2, 8, 10, 16, 36 and the invalid 1 and 37 (EINVAL), signs, `0x`, `0b` and `0` marks, digits out of the base, and
// runs long enough to overflow. Texts for strtod: white space, signs, the words inf, infinity and nan (with and without
// a "(chars)" part) in any case and cut short, hex numbers with and without points and binary exponents (long
// mantissas, halfway cases, the edges of the range, subnormals, overflow), "0x" with nothing after it, decimal numbers
// with half-written exponents, and junk after each. glibc's strtod, which the engine's C++ calls on Linux (see the
// .only file). Our own code.
#include "c_abi.hpp"
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cfloat>
#include <cstring>
#include <string>

extern "C" {
OKAY_C uint64_t okay_strtod_prefix_read(const char* text, uint64_t n, double* out, int32_t* status);
OKAY_C uint64_t okay_strtod_prefix_read_float(const char* text, uint64_t n, float* out, int32_t* status);
OKAY_C uint64_t okay_strtod_prefix_read_long(const char* text, uint64_t n, uint32_t base, int64_t* out, int32_t* status);
OKAY_C uint64_t okay_strtod_prefix_read_unsigned(const char* text, uint64_t n, uint32_t base, uint64_t* out,
                                                 int32_t* status);
}

namespace {
uint64_t s = 0x6a09e667f3bcc908ULL;
uint64_t Next() {
    s ^= s >> 12;
    s ^= s << 25;
    s ^= s >> 27;
    return s * 0x2545F4914F6CDD1DULL;
}
// glibc reports a result below the smallest normal number by the processor's rule, which C leaves to each
// implementation: on x86-64 it looks after rounding, on arm64 before rounding. They differ only when the result rounded
// up to the smallest normal number itself. There the reference is fixed to the after-rounding rule (x86-64's answer,
// and the one okay.text gives on every target): out of range only when the exact value lies below the midpoint of the
// smallest normal number and the number just below it with the exponent unbounded. strtold reads the exact value
// (64 or more bits of mantissa: a text would need to sit within 2^-40 of an ulp of that midpoint to be misjudged).
bool OutOfRange(const std::string& t, double want, bool erange) {
    if (std::fabs(want) != DBL_MIN) return erange;
    const long double x = std::fabs(std::strtold(t.c_str(), nullptr));
    return x < (long double)DBL_MIN - std::ldexp(1.0L, -1075);
}
// The same rule for a float: out of range only below the midpoint of FLT_MIN and the float just below it (2^-150 under
// FLT_MIN, with the exponent unbounded).
bool OutOfRangeFloat(const std::string& t, float want, bool erange) {
    if (std::fabs(want) != FLT_MIN) return erange;
    const long double x = std::fabs(std::strtold(t.c_str(), nullptr));
    return x < (long double)FLT_MIN - std::ldexp(1.0L, -150);
}
uint32_t Below(uint32_t n) { return uint32_t(Next() % n); }
bool single = false;   // the texts are for strtof: hex exponents near a float's range

const char* Pick(const char* const* list, uint32_t n) { return list[Below(n)]; }

std::string HexDigits(int n) {
    static const char d[] = "0123456789abcdefABCDEF";
    std::string t;
    for (int i = 0; i < n; ++i) {
        const uint32_t k = Below(10) == 0 ? 0 : Below(22);
        t += d[k];
    }
    return t;
}

std::string Hex() {
    std::string t = Below(2) == 0 ? "0x" : "0X";
    const uint32_t kind = Below(5);
    if (kind == 0) {   // a double's own hex text, nudged at the last place
        uint64_t b = Next();
        double v;
        std::memcpy(&v, &b, 8);
        if (single) {
            const uint32_t b32 = uint32_t(b);
            float f;
            std::memcpy(&f, &b32, 4);
            v = f;
        }
        if (!std::isfinite(v)) v = 1.5;
        char buf[64];
        std::snprintf(buf, sizeof buf, "%a", std::fabs(v));
        t = buf;
        if (Below(2) == 0) {
            const char* more = Below(2) == 0 ? "8" : "80000001";   // halfway, and just above it
            t.insert(t.find('p'), more);
        }
        return t;
    }
    const int whole = int(Below(22));
    t += HexDigits(whole);
    if (Below(2) == 0) {
        t += '.';
        const int frac = int(Below(22));
        t += HexDigits(frac);
    }
    if (Below(3) != 0) {
        t += Below(2) == 0 ? 'p' : 'P';
        const uint32_t sign = Below(3);
        if (sign == 0) t += '-';
        if (sign == 1) t += '+';
        static const int exps[] = {0, 1, 4, 52, 53, 1020, 1023, 1024, 1025, 1074, 1075, 1076, 1080, 1100, 2000, 99999};
        static const int fexps[] = {0, 1, 4, 23, 24, 100, 126, 127, 128, 129, 140, 149, 150, 151, 160, 99999};
        if (Below(8) != 0) {
            const int e = single ? fexps[Below(16)] : exps[Below(16)];
            t += std::to_string(e);
        }
    }
    return t;
}

std::string Text() {
    static const char* const lead[] = {"", "", "", " ", "\t", "\n", "\v\f\r ", "  "};
    static const char* const signs[] = {"", "", "", "-", "+", "--", "+-"};
    static const char* const tails[] = {"", "", "", "x", " 1", "e", "e+", "e5", "p3", ".", "..5", "(", ")", "abc", "_"};
    static const char* const words[] = {"inf", "INF", "Infinity", "infinit", "infinityx", "in", "nan", "NaN", "nan()",
                                        "nan(123abc_)", "nan(1 2)", "nan(", "nanx", "NAN(x)", "i", "n", "infINITY",
                                        "0x", "0X", "0x.", "0x.p1", "0xg", "0x.8", "0xp3", "x1", "."};
    std::string t = Pick(lead, 8);
    t += Pick(signs, 7);
    const uint32_t kind = Below(4);
    if (kind == 0) {
        t += Pick(words, sizeof words / sizeof words[0]);
    } else if (kind == 1 || kind == 2) {
        t += Hex();
    } else {
        static const char* const decs[] = {"1", "1.5", ".5", "5.", "1e10", "1e", "1e+", "1e-x", "2.5E-3", "1e400",
                                           "1e-400", "4.9e-324", "2.4703282292062327e-324", "0", "00.000e0",
                                           "123456789012345678901234567890", "1.7976931348623157e308",
                                           "1.7976931348623159e308", "2.2250738585072011e-308"};
        static const char* const fdecs[] = {"1", "1.5", ".5", "1e", "3.4028235e38", "3.4028236e38", "3.40282357e38",
                                            "1.17549435e-38", "1.1754942e-38", "1.4e-45", "7.0064923e-46",
                                            "7.0064924e-46", "16777217", "16777219", "0.1", "1e39", "1e-50",
                                            "1.00000005960464477539062500000000001", "33554431"};
        if (single)
            t += Pick(fdecs, sizeof fdecs / sizeof fdecs[0]);
        else
            t += Pick(decs, sizeof decs / sizeof decs[0]);
    }
    t += Pick(tails, sizeof tails / sizeof tails[0]);
    return t;
}

// A text for strtoll / strtoull in base `base`: white space, signs, a `0x` or `0` mark, digits (some outside the base),
// sometimes long enough to overflow, then junk.
std::string WholeText() {
    static const char* const lead[] = {"", "", "", " ", "\t", "\n\v\f\r ", "x"};
    static const char* const signs[] = {"", "", "", "-", "+", "--", "+-"};
    static const char* const marks[] = {"", "", "", "0x", "0X", "0", "00", "0x0", "0xg", "0b", "0B", "0b2"};
    static const char* const tails[] = {"", "", " 1", "x", ".5", "g", "Z", "_", "-"};
    static const char* const edges[] = {"9223372036854775807", "9223372036854775808", "9223372036854775809",
                                        "18446744073709551615", "18446744073709551616", "7fffffffffffffff",
                                        "8000000000000000", "ffffffffffffffff", "10000000000000000",
                                        "1777777777777777777777", "2000000000000000000000", "3w5e11264sgsf",
                                        "3w5e11264sgsg"};
    std::string t = Pick(lead, 7);
    t += Pick(signs, 7);
    t += Pick(marks, 12);
    if (Below(4) == 0) {
        t += Pick(edges, 13);
    } else {
        static const char d[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
        const int n = int(Below(Below(3) == 0 ? 40 : 8));
        for (int i = 0; i < n; ++i) t += d[Below(Below(2) == 0 ? 10 : 62)];
    }
    t += Pick(tails, 9);
    return t;
}

bool SameDouble(double a, double b) {
    if (std::isnan(a) && std::isnan(b)) return std::signbit(a) == std::signbit(b);
    uint64_t x, y;
    std::memcpy(&x, &a, 8);
    std::memcpy(&y, &b, 8);
    return x == y;
}
} // namespace

int main() {
    int bad = 0, shown = 0, ranged = 0, nonumber = 0;
    const int count = 300000;
    for (int i = 0; i < count; ++i) {
        const std::string t = Text();
        errno = 0;
        char* end = nullptr;
        const double a = std::strtod(t.c_str(), &end);
        const bool range = OutOfRange(t, a, errno == ERANGE);
        const uint64_t used = uint64_t(end - t.c_str());
        double b = -1.0;
        int32_t status = -1;
        const uint64_t usedB = okay_strtod_prefix_read(t.data(), t.size(), &b, &status);
        if (range) ++ranged;
        if (used == 0) ++nonumber;
        if (SameDouble(a, b) && used == usedB && range == (status == 2)) continue;
        ++bad;
        if (shown++ < 10)
            std::printf("  #%d [%s]: C %a used %llu%s, OkayScript %a used %llu status %d\n", i, t.c_str(), a,
                        (unsigned long long)used, range ? " ERANGE" : "", b, (unsigned long long)usedB, int(status));
    }
    std::printf("ReadF64Prefix: %d compared, %d differ (%d out of range, %d with no number)\n", count, bad, ranged, nonumber);
    const int badDouble = bad;

    single = true;
    int fbad = 0, franged = 0, fnonumber = 0;
    shown = 0;
    for (int i = 0; i < count; ++i) {
        const std::string t = Text();
        errno = 0;
        char* end = nullptr;
        float a = std::strtof(t.c_str(), &end);
        const bool range = OutOfRangeFloat(t, a, errno == ERANGE);
        // glibc 2.39's strtof rounds a hexadecimal text whose result is below FLT_MIN as if the bits past the float's
        // last place were not there (0x1.cd4e11p-130 gives 0x1.cd4ep-130; the decimal text of the same value gives
        // 0x1.cd4e2p-130, the nearest). There the reference is strtold's exact value rounded once to a float (a
        // long double holds a 64-bit significand; the texts here have at most 21 hex digits, so a second rounding
        // could only matter for a text within 2^-40 of a halfway point).
        if (std::isfinite(a) && std::fabs(a) < FLT_MIN &&
            (t.find('x') != std::string::npos || t.find('X') != std::string::npos))
            a = (float)std::strtold(t.c_str(), nullptr);
        const uint64_t used = uint64_t(end - t.c_str());
        float b = -1.0f;
        int32_t status = -1;
        const uint64_t usedB = okay_strtod_prefix_read_float(t.data(), t.size(), &b, &status);
        if (range) ++franged;
        if (used == 0) ++fnonumber;
        if (SameDouble(a, b) && used == usedB && range == (status == 2)) continue;
        ++fbad;
        if (shown++ < 10)
            std::printf("  #%d [%s]: C %a used %llu%s, OkayScript %a used %llu status %d\n", i, t.c_str(), double(a),
                        (unsigned long long)used, range ? " ERANGE" : "", double(b), (unsigned long long)usedB, int(status));
    }
    std::printf("ReadF32Prefix: %d compared, %d differ (%d out of range, %d with no number)\n", count, fbad, franged,
                fnonumber);

    static const uint32_t bases[] = {0, 0, 2, 8, 10, 10, 10, 16, 16, 36, 1, 37};
    int ibad = 0, iranged = 0, inone = 0;
    shown = 0;
    const int wholeCount = 200000;
    for (int i = 0; i < wholeCount; ++i) {
        const std::string t = WholeText();
        const uint32_t base = bases[Below(12)];
        const bool isUnsigned = Below(2) == 0;
        char* end = nullptr;
        errno = 0;
        uint64_t a = 0;
        if (isUnsigned)
            a = std::strtoull(t.c_str(), &end, int(base));
        else
            a = uint64_t(std::strtoll(t.c_str(), &end, int(base)));
        const int err = errno;
        uint64_t used = uint64_t(end - t.c_str());
        if (err == EINVAL) used = 0;   // glibc leaves end at the start for a bad base
        uint64_t b = 1;
        int32_t status = -1;
        uint64_t usedB = 0;
        if (isUnsigned) {
            usedB = okay_strtod_prefix_read_unsigned(t.data(), t.size(), base, &b, &status);
        } else {
            int64_t v = 1;
            usedB = okay_strtod_prefix_read_long(t.data(), t.size(), base, &v, &status);
            b = uint64_t(v);
        }
        if (err == ERANGE) ++iranged;
        if (used == 0) ++inone;
        const int want = err == ERANGE ? 2 : err == EINVAL ? 1 : 0;
        if (a == b && used == usedB && want == status) continue;
        ++ibad;
        if (shown++ < 10)
            std::printf("  #%d [%s] base %u %s: C %llu used %llu errno %d, OkayScript %llu used %llu status %d\n", i,
                        t.c_str(), base, isUnsigned ? "strtoull" : "strtoll", (unsigned long long)a,
                        (unsigned long long)used, err, (unsigned long long)b, (unsigned long long)usedB, int(status));
    }
    std::printf("ReadI64Prefix and ReadU64Prefix: %d compared, %d differ (%d out of range, %d with no number)\n",
                wholeCount, ibad, iranged, inone);
    const bool same = badDouble == 0 && fbad == 0 && ibad == 0;
    std::printf("%s\n", same ? "identical" : "DIFFERENT");
    return same ? 0 : 1;
}
