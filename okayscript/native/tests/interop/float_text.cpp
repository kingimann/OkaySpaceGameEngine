// okay.text's ParseF32Status and AppendGeneral (float_text.okay, design note 89) against the C library: strtof (the
// nearest float in one rounding, errno ERANGE on overflow and on an inexact result below the smallest normal float)
// and printf("%.*g") (precision 1 to 17). Texts: decimal numbers of every length, halfway cases between floats (the
// two-rounding trap), the edges of the float range, subnormals, signs, points, exponents, and junk. Numbers: random
// bits (every exponent, subnormals, zeros, infinities, NaNs) and floats widened to double (what "%.9g" of a float
// writes). Our own code.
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
OKAY_C int32_t okay_float_text_parse_f32(const char* text, uint64_t n, float* out);
OKAY_C uint64_t okay_float_text_general(double v, uint64_t precision, char* out, uint64_t room);
}

namespace {
uint64_t s = 0x9e3779b97f4a7c15ULL;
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
int RangeStatus(const std::string& t, float want, bool erange) {
    if (std::fabs(want) != FLT_MIN) return erange ? 2 : 0;
    const long double x = std::fabs(std::strtold(t.c_str(), nullptr));
    return x < (long double)FLT_MIN - std::ldexp(1.0L, -151) ? 2 : 0;
}
uint32_t Below(uint32_t n) { return uint32_t(Next() % n); }

// A decimal text: often the exact halfway point between two neighbouring floats (written with every digit), nudged a
// digit up or down now and then; else random digits, points and exponents.
std::string Text() {
    char buf[1200];
    const uint32_t kind = Below(6);
    if (kind == 0) {   // halfway between float f and the next one up, exactly (a double holds it)
        uint32_t b = uint32_t(Next()) & 0x7f7fffffu;
        float f;
        std::memcpy(&f, &b, 4);
        const double mid = (double(f) + double(std::nextafterf(f, INFINITY))) / 2;
        std::snprintf(buf, sizeof buf, "%.*e", 60 + int(Below(700)), mid);
        std::string t = buf;
        if (Below(3) == 0) {   // nudge: the last nonzero digit before the exponent goes one up or down
            const size_t e = t.find('e');
            size_t k = e;
            while (k > 0 && (t[k - 1] == '0' || t[k - 1] == '.')) --k;
            if (k > 0 && t[k - 1] >= '1' && t[k - 1] <= '8') t[k - 1] = char(t[k - 1] + (Below(2) ? 1 : -1));
        }
        return t;
    }
    if (kind == 1) {   // a float written with 9 significant digits, or fewer
        uint32_t b = uint32_t(Next());
        float f;
        std::memcpy(&f, &b, 4);
        if (std::isnan(f)) f = 1.5f;
        std::snprintf(buf, sizeof buf, "%.*g", 1 + int(Below(12)), double(f));
        return buf;
    }
    if (kind == 2) {   // the edges: the largest float, the smallest normal and subnormal, and around them
        static const char* edges[] = {"3.40282347e38", "3.40282356779733661637539395458142568448e38",
                                      "3.40282356779733661637539395458142568447e38", "3.4028236e38", "1.17549435e-38",
                                      "1.40129846e-45", "7.00649232e-46", "7.0064923216240862e-46", "7.0064924e-46",
                                      "1e-50", "0e999999", "1e999999", "-0", "+0.0", "1.17549421e-38", "2.8e-45"};
        return edges[Below(sizeof edges / sizeof edges[0])];
    }
    std::string t;
    if (Below(3) == 0) t += Below(2) ? '-' : '+';
    const int digits = int(Below(kind == 3 ? 12 : 40));
    for (int i = 0; i < digits; ++i) t += char('0' + Below(10));
    if (Below(2)) {
        t += '.';
        const int more = int(Below(kind == 3 ? 10 : 50));
        for (int i = 0; i < more; ++i) t += char('0' + Below(10));
    }
    if (Below(2)) {
        t += Below(2) ? 'e' : 'E';
        if (Below(2)) t += Below(2) ? '-' : '+';
        const int ed = int(Below(4));
        for (int i = 0; i < ed; ++i) t += char('0' + Below(10));
    }
    if (Below(25) == 0) {   // one junk character somewhere: two draws, in a fixed order (C++ leaves argument order open)
        const char junk = "x. e-+"[Below(6)];
        t.insert(Below(uint32_t(t.size() + 1)), 1, junk);
    }
    return t;
}
} // namespace

int main() {
    int bad = 0, compared = 0, ranged = 0;
    for (int i = 0; i < 200000; ++i) {
        const std::string t = Text();
        // strtof's answer when the whole text is a number; else "not a number"
        char* end = nullptr;
        errno = 0;
        const float want = std::strtof(t.c_str(), &end);
        const bool whole = !t.empty() && end == t.c_str() + t.size() && t.find_first_of("xXiInN") == std::string::npos &&
                           (t[0] != ' ');
        const int wantStatus = whole ? RangeStatus(t, want, errno == ERANGE) : 1;
        float got = 0.0f;
        const int status = okay_float_text_parse_f32(t.data(), t.size(), &got);
        ++compared;
        if (status == 2) ++ranged;
        if (status != wantStatus || (status != 1 && std::memcmp(&want, &got, 4) != 0)) {
            if (bad++ < 10) std::printf("  ParseF32 [%s]: C %d %a, OkayScript %d %a\n", t.c_str(), wantStatus, want, status, got);
        }
    }
    std::printf("ParseF32Status: %d compared, %d differ (%d out of range)\n", compared, bad, ranged);
    int bad2 = 0, compared2 = 0;
    for (int i = 0; i < 200000; ++i) {
        double v;
        const uint32_t kind = Below(4);
        if (kind == 0) {
            uint64_t b = Next();
            std::memcpy(&v, &b, 8);
        } else if (kind == 1) {
            uint32_t b = uint32_t(Next());
            float f;
            std::memcpy(&f, &b, 4);
            v = f;
        } else if (kind == 2) {   // round numbers and halves, where a tie can happen
            const int64_t whole = int64_t(Next() % 2000001) - 1000000;   // three draws, in a fixed order
            const uint32_t halves = Below(12);
            const int ten = int(Below(20)) - 10;
            v = double(whole) / double(1u << halves) * std::pow(10.0, ten);
        } else {
            v = double(int64_t(Next() % 100000)) * std::pow(10.0, int(Below(40)) - 20);
        }
        const int p = int(Below(18));
        char want[128], got[128];
        std::snprintf(want, sizeof want, "%.*g", p, v);
        const uint64_t n = okay_float_text_general(v, uint64_t(p), got, sizeof got - 1);
        got[n < sizeof got ? n : sizeof got - 1] = 0;
        ++compared2;
        if (std::strcmp(want, got) != 0 && bad2++ < 10) std::printf("  %%.%dg of %a: C [%s], OkayScript [%s]\n", p, v, want, got);
    }
    std::printf("AppendGeneral: %d compared, %d differ\n", compared2, bad2);
    std::printf("%s\n", bad || bad2 ? "DIFFERENT" : "identical");
    return bad || bad2 ? 1 : 0;
}
