// okay::numparse (engine/include/okay/Core/NumberParse.hpp): C-style numbers read by our own code, the same on every
// platform. Hand-worked values (exact bits, worked out from IEEE 754: 0x1p-2 is 0.25, 0.1 rounds to 0x3fb999999999999a,
// halfway cases go to the even neighbour), the grammar's edges (what is used and what is left), the integer readers'
// limits; and where the C library is glibc, random texts against strtod, strtof, strtol and strtoull bit for bit
// (OKAY_NUMPARSE_ITERS sets how many; default 200000). Our own code.
#include "okay/Core/NumberParse.hpp"

#include <cerrno>
#include <cinttypes>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace np = okay::numparse;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static std::uint64_t DBits(double d) { std::uint64_t b; std::memcpy(&b, &d, 8); return b; }
static std::uint32_t FBits(float f) { std::uint32_t b; std::memcpy(&b, &f, 4); return b; }

static void Double(const char* text, std::uint64_t bits, std::size_t used, bool range = false) {
    double v = -1; bool r = !range;
    const std::size_t n = np::ReadDouble(text, v, &r);
    if (DBits(v) != bits || n != used || r != range) {
        std::printf("FAIL ReadDouble(\"%s\"): %016" PRIx64 " used %zu range %d, want %016" PRIx64 " used %zu range %d\n",
                    text, DBits(v), n, (int)r, bits, used, (int)range);
        ++g_fail;
    }
}
static void Float(const char* text, std::uint32_t bits, std::size_t used, bool range = false) {
    float v = -1; bool r = !range;
    const std::size_t n = np::ReadFloat(text, v, &r);
    if (FBits(v) != bits || n != used || r != range) {
        std::printf("FAIL ReadFloat(\"%s\"): %08x used %zu range %d, want %08x used %zu range %d\n", text, FBits(v), n,
                    (int)r, bits, used, (int)range);
        ++g_fail;
    }
}

static void HandWorked() {
    Double("0", 0, 1);
    Double("-0", 0x8000000000000000ull, 2);
    Double("  \t\n+1.5xyz", 0x3ff8000000000000ull, 8);
    Double("0.1", 0x3fb999999999999aull, 3);
    Double("0.25", 0x3fd0000000000000ull, 4);
    Double("0x1p-2", 0x3fd0000000000000ull, 6);
    Double("0X.8P1", 0x3ff0000000000000ull, 6);
    Double("0x", 0, 1);                       // the 0 alone
    Double("0x.p1", 0, 1);
    Double("0x1p", 0x3ff0000000000000ull, 3);  // 'p' with no digits is not used
    Double("1e", 0x3ff0000000000000ull, 1);
    Double("1e+", 0x3ff0000000000000ull, 1);
    Double("1e-2x", DBits(0.01), 4);
    Double(".5", 0x3fe0000000000000ull, 2);
    Double("5.", 0x4014000000000000ull, 2);
    Double(".", 0, 0);
    Double("-", 0, 0);
    Double("abc", 0, 0);
    Double("inf", 0x7ff0000000000000ull, 3);
    Double("-Infinity!", 0xfff0000000000000ull, 9);
    Double("infin", 0x7ff0000000000000ull, 3);
    Double("nan", 0x7ff8000000000000ull, 3);
    Double("-NaN", 0xfff8000000000000ull, 4);
    Double("nan(abc_1)z", 0x7ff8000000000000ull, 10);
    Double("nan(ab-)", 0x7ff8000000000000ull, 3);
    Double("1e400", 0x7ff0000000000000ull, 5, true);
    Double("-1e-400", 0x8000000000000000ull, 7, true);
    Double("1.7976931348623157e308", 0x7fefffffffffffffull, 22);
    Double("1.7976931348623159e308", 0x7ff0000000000000ull, 22, true);   // past the halfway point to 2^1024
    Double("4.9406564584124654e-324", 1, 23, true);                        // the smallest subnormal (inexact)
    Double("2.4703282292062328e-324", 1, 23, true);                        // just above half of it: rounds up
    Double("2.4703282292062327e-324", 0, 23, true);                        // just below half: zero
    Double("2.2250738585072014e-308", 0x0010000000000000ull, 23);          // the smallest normal
    Double("9007199254740993", 0x4340000000000000ull, 16);                 // 2^53 + 1: halfway, ties to even (down)
    Double("9007199254740995", 0x4340000000000002ull, 16);                 // 2^53 + 3: halfway, ties to even (up)
    Double("9007199254740993.0000000000000000000000001", 0x4340000000000001ull, 42);   // just above halfway: up
    Double("0x1.00000000000008p0", 0x3ff0000000000000ull, 20);             // halfway in hex: even (down)
    Double("0x1.00000000000018p0", 0x3ff0000000000002ull, 20);             // halfway in hex: even (up)
    Double("0x1.000000000000080000000001p0", 0x3ff0000000000001ull, 30);   // just above halfway
    Float("0.1", 0x3dcccccd, 3);
    Float("3.4028235e38", 0x7f7fffff, 12);
    Float("3.40282356e38", 0x7f7fffff, 13);    // just below the halfway point to 2^128
    Float("3.4028236e38", 0x7f800000, 12, true);
    Float("3.5e38", 0x7f800000, 6, true);
    Float("1e-46", 0, 5, true);
    Float("1.4e-45", 1, 7, true);
    Float("nan", 0x7fc00000, 3);
    Float("-inf", 0xff800000, 4);
    Float("0x1p-149", 1, 8);
    Float("0x1p-150", 0, 8, true);           // exactly half the smallest subnormal: ties to even (zero)
    Float("0x1.8p-150", 1, 10, true);
    // strtof rounds once: 1.00000005960464477539062500001 is just above the float halfway point 1 + 2^-24, so it is
    // 1 + 2^-23; through a double it would first round to the halfway point and then to 1.
    Float("1.00000005960464477539062500001", 0x3f800001, 31);
    Float("1.000000059604644775390625", 0x3f800000, 26);   // exactly halfway: even (down)

    std::int64_t l = 7; bool r = false;
    CHECK(np::ReadLong("  -42z", l, &r) == 5 && l == -42 && !r);
    CHECK(np::ReadLong("9223372036854775807", l, &r) == 19 && l == INT64_MAX && !r);
    CHECK(np::ReadLong("9223372036854775808", l, &r) == 19 && l == INT64_MAX && r);
    CHECK(np::ReadLong("-9223372036854775808", l, &r) == 20 && l == INT64_MIN && !r);
    CHECK(np::ReadLong("-99999999999999999999999", l, &r) == 24 && l == INT64_MIN && r);
    CHECK(np::ReadLong("+", l, &r) == 0 && l == 0);
    CHECK(np::ReadLong("0x10", l, &r) == 1 && l == 0);
    std::uint64_t u = 7;
    CHECK(np::ReadULong("18446744073709551615", u, &r) == 20 && u == UINT64_MAX && !r);
    CHECK(np::ReadULong("18446744073709551616", u, &r) == 20 && u == UINT64_MAX && r);
    CHECK(np::ReadULong("-1", u, &r) == 2 && u == UINT64_MAX && !r);
    CHECK(np::ReadULong("-099999999999999999999", u, &r) == 22 && u == UINT64_MAX && r);   // a recording's seed line
    // GText: "%g" with NaN and infinity spelled the same on every C runtime (MinGW drops a NaN's sign)
    CHECK(np::GText(0.25) == "0.25" && np::GText(-2.0f) == "-2" && np::GText(1e30) == "1e+30" && np::GText(0.0) == "0");
    CHECK(np::GText(std::nan("")) == "nan" && np::GText(-std::nan("")) == "-nan");
    CHECK(np::GText(HUGE_VAL) == "inf" && np::GText(-HUGE_VAL) == "-inf");
    CHECK(np::ReadULong("-0", u, &r) == 2 && u == 0);
    CHECK(np::ReadULong(" x", u, &r) == 0 && u == 0);
    CHECK(np::Atoi("4294967297") == 1);           // glibc: 64-bit long, then the low 32 bits
    CHECK(np::Atoi("2147483648") == INT32_MIN);
    CHECK(np::Atoi("-1") == -1);
    CHECK(np::Atoi("99999999999999999999") == -1);   // saturates to INT64_MAX, whose low 32 bits are all ones
    // Atol: strtoll into 64 bits on every platform (the community headers' row readers use it in place of std::atol,
    // whose `long` is 32 bits on Windows)
    CHECK(np::Atol("42") == 42 && np::Atol("  -7x") == -7 && np::Atol("") == 0 && np::Atol("abc") == 0 && np::Atol("+") == 0);
    CHECK(np::Atol("99999999999999999999") == INT64_MAX && np::Atol("-99999999999999999999") == INT64_MIN);
    CHECK(np::Atol("2147483648") == 2147483648LL && np::Atol("9007199254740993") == 9007199254740993LL);
    CHECK(np::Atof("0x1p-2") == 0.25);
    // A string_view that is not NUL-terminated, and one with a NUL inside.
    const std::string t = std::string("12") + '\0' + "3";
    CHECK(np::Atof(std::string_view(t)) == 12.0);
    CHECK(np::Atof(std::string_view("125", 2)) == 12.0);
}

#if defined(__GLIBC__)
// Random texts in the C grammar (and damaged ones), against glibc bit for bit.
static std::uint64_t g_s = 0x9E3779B97F4A7C15ull;
static std::uint32_t Next(std::uint32_t n) {
    g_s ^= g_s >> 12; g_s ^= g_s << 25; g_s ^= g_s >> 27;
    return (std::uint32_t)((g_s * 0x2545F4914F6CDD1DULL) >> 33) % n;
}
static std::string RandomText() {
    static const char* const kParts[] = {"inf", "infinity", "nan", "nan(x_1)", "nan(", "0x", "0X", "e", "E", "p", "P",
                                         ".", "-", "+", " ", "\t", "0", "00000", "1", "9", "5", "a", "f", "x", ")"};
    std::string t;
    const int mode = (int)Next(4);
    if (mode == 0) {   // pieces of the grammar in any order
        for (int k = 0, n = 1 + (int)Next(8); k < n; ++k) t += kParts[Next(sizeof kParts / sizeof *kParts)];
    } else {           // a well-formed decimal or hexadecimal number, near halfway points often
        if (Next(3) == 0) t += Next(2) ? "-" : "+";
        const bool hex = mode == 1;
        if (hex) t += "0x";
        const char* digits = hex ? "0123456789abcdef" : "0123456789";
        const int base = hex ? 16 : 10;
        for (int k = 0, n = (int)Next(Next(5) == 0 ? 60 : 20); k < n; ++k) t += digits[Next((std::uint32_t)base)];
        if (Next(2)) {
            t += '.';
            for (int k = 0, n = (int)Next(Next(5) == 0 ? 60 : 20); k < n; ++k) t += digits[Next((std::uint32_t)base)];
        }
        if (mode == 3) t = "4.940656458412465441765687928682213723651e-324" + std::string(Next(2) ? "1" : "");
        if (Next(2)) {
            t += hex ? 'p' : 'e';
            if (Next(2)) t += Next(2) ? "-" : "+";
            t += std::to_string(Next(hex ? 1200 : 400));
        }
    }
    if (Next(10) == 0) t += kParts[Next(sizeof kParts / sizeof *kParts)];
    return t;
}
static void AgainstGlibc() {
    const char* env = std::getenv("OKAY_NUMPARSE_ITERS");
    const long iters = env ? std::atol(env) : 200000;
    int shown = 0;
    for (long i = 0; i < iters; ++i) {
        const std::string t = RandomText();
        char* end = nullptr;
        errno = 0;
        const double cd = std::strtod(t.c_str(), &end);
        const bool cdr = errno == ERANGE;
        double od = 0; bool odr = false;
        const std::size_t on = np::ReadDouble(t, od, &odr);
        const bool nanSame = std::isnan(cd) && std::isnan(od) && std::signbit(cd) == std::signbit(od);
        if ((DBits(cd) != DBits(od) && !nanSame) || (std::size_t)(end - t.c_str()) != on || cdr != odr) {
            if (shown++ < 10) std::printf("FAIL strtod(\"%s\"): glibc %016" PRIx64 " %zu %d, ours %016" PRIx64 " %zu %d\n", t.c_str(),
                                          DBits(cd), (std::size_t)(end - t.c_str()), (int)cdr, DBits(od), on, (int)odr);
            ++g_fail;
        }
        errno = 0;
        const float cf = std::strtof(t.c_str(), &end);
        const bool cfr = errno == ERANGE;
        float of = 0; bool ofr = false;
        const std::size_t fn = np::ReadFloat(t, of, &ofr);
        const bool fnan = std::isnan(cf) && std::isnan(of) && std::signbit(cf) == std::signbit(of);
        if ((FBits(cf) != FBits(of) && !fnan) || (std::size_t)(end - t.c_str()) != fn || cfr != ofr) {
            if (shown++ < 10) std::printf("FAIL strtof(\"%s\"): glibc %08x %d, ours %08x %d\n", t.c_str(), FBits(cf),
                                          (int)cfr, FBits(of), (int)ofr);
            ++g_fail;
        }
        errno = 0;
        const long long cl = std::strtoll(t.c_str(), &end, 10);
        std::int64_t ol = 0;
        const std::size_t ln = np::ReadLong(t, ol);
        const std::size_t cln = end == t.c_str() ? 0 : (std::size_t)(end - t.c_str());
        if (cl != ol || cln != ln || std::atoi(t.c_str()) != np::Atoi(t) || cl != np::Atol(t)) {
            if (shown++ < 10) std::printf("FAIL strtoll(\"%s\")\n", t.c_str());
            ++g_fail;
        }
        const unsigned long long cu = std::strtoull(t.c_str(), &end, 10);
        std::uint64_t ou = 0;
        const std::size_t un = np::ReadULong(t, ou);
        if (cu != ou || (end == t.c_str() ? 0 : (std::size_t)(end - t.c_str())) != un) {
            if (shown++ < 10) std::printf("FAIL strtoull(\"%s\")\n", t.c_str());
            ++g_fail;
        }
    }
    std::printf("against glibc: %ld texts\n", iters);
}
#endif

int main() {
    HandWorked();
#if defined(__GLIBC__)
    AgainstGlibc();
#endif
    if (g_fail) { std::printf("number_parse: %d failed\n", g_fail); return 1; }
    std::printf("number_parse: all passed\n");
    return 0;
}
