// okay.text's ReadF64Prefix (strtod_prefix.okay, design note 91) against the C library's strtod: the value (its bits; a
// NaN only as a NaN with its sign), how many bytes were used (strtod's end pointer), and errno ERANGE. Texts: white
// space, signs, the words inf, infinity and nan (with and without a "(chars)" part) in any case and cut short, hex
// numbers with and without points and binary exponents (long mantissas, halfway cases, the edges of the range,
// subnormals, overflow), "0x" with nothing after it, decimal numbers with half-written exponents, and junk after each.
// glibc's strtod, which the engine's C++ calls on Linux (see the .only file). Our own code.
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
uint32_t Below(uint32_t n) { return uint32_t(Next() % n); }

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
        if (Below(8) != 0) {
            const int e = exps[Below(16)];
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
        t += Pick(decs, sizeof decs / sizeof decs[0]);
    }
    t += Pick(tails, sizeof tails / sizeof tails[0]);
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
    std::printf("%s\n", bad == 0 ? "identical" : "DIFFERENT");
    return bad == 0 ? 0 : 1;
}
