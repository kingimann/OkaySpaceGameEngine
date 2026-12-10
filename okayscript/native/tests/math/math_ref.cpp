// math_ref: the <cmath> side of the okay.math comparison (run_math.sh, docs/scripting/okayscript_systems_design.md 24).
//   math_ref <id>                          read records of three u64 (argument bits, argument bits, okay.math's result
//                                          bits) from standard input, compute g++'s <cmath> result for each, print
//   math_ref --bench <id> <lo> <hi> <reps> <seed>
//                                          time <cmath> on the inputs bench.okay makes (same generator), ns per call
// Ids: 0..48 f64 (the table in run_math.sh), 64..112 the f32 functions. Our own code; the reference is the C++ library
// g++ links on this machine (glibc's libm), and long double functions estimate each side's true error.
// Min and max follow IEEE 754-2019 minimumNumber / maximumNumber for two zeros (-0 below +0), as okay.math documents;
// glibc's fmin/fmax return their first argument there and NaN for a signalling NaN, so there the IEEE answer is the
// reference. Likewise pow(1, y), pow(x, 0) and hypot(inf, y) follow C Annex F (1, 1, +inf) also when the other argument
// is a signalling NaN, where glibc's powf and hypotf return NaN.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using u64 = std::uint64_t;

static double D(u64 b) { double d; std::memcpy(&d, &b, 8); return d; }
static u64 B(double d) { u64 b; std::memcpy(&b, &d, 8); return b; }
static float F(u64 b) { std::uint32_t w = static_cast<std::uint32_t>(b); float f; std::memcpy(&f, &w, 4); return f; }
static u64 BF(float f) { std::uint32_t w; std::memcpy(&w, &f, 4); return w; }

static const char* kNames[49] = {"Sqrt", "Abs", "Floor", "Ceil", "Trunc", "Round", "Sin", "Cos", "Tan", "Asin",
                                 "Acos", "Atan", "Exp", "Exp2", "Log", "Log2", "Log10", "Min", "Max", "Fmod",
                                 "Atan2", "Pow", "Hypot", "CopySign", "Clamp", "IsNan", "IsInf", "IsFinite",
                                 "RoundEven", "MinOrFirst", "MaxOrFirst", "Cbrt", "Expm1", "Log1p", "Sinh",
                                 "Cosh", "Tanh", "Asinh", "Acosh", "Atanh", "Ldexp", "NextAfter", "Frexp",
                                 "FmaError", "Fma", "Erf", "Erfc", "Gamma", "LogGamma"};

// Exact functions (28..30, 40..42): any difference from the reference fails, not only one over 1 ulp.
static bool Exact(int f) { return (f >= 28 && f <= 30) || (f >= 40 && f <= 44); }

// Ldexp's power from the second argument (fns.okay's Scale): 120 y toward zero, at most 2,500 either way, 0 for NaN.
static int Scale(double y) { return std::isnan(y) ? 0 : static_cast<int>(std::clamp(std::trunc(y * 120.0), -2500.0, 2500.0)); }

template <class T> static T Mantissa(T x) { int e = 0; return std::frexp(x, &e); }

// RoundEven by the IEEE 754-2019 rule itself (roundToIntegralTiesToEven), independent of the C library's nearbyint:
// below 2^52 a double's floor and its distance to it are exact; above it every double is an integer. A zero result
// keeps x's sign.
static double TiesToEvenRule(double x) {
    if (!(std::fabs(x) < 4503599627370496.0)) return x;  // integers, infinities, NaN
    double lo = std::floor(x);
    double d = x - lo;  // exact: in [0, 1)
    double r = lo;
    if (d > 0.5) r = lo + 1;
    else if (d == 0.5) r = (std::fmod(lo, 2.0) == 0) ? lo : lo + 1;
    return r == 0 ? std::copysign(0.0, x) : r;
}

// IEEE 754-2019 minimumNumber / maximumNumber: a NaN (quiet or signalling) counts as missing.
static double Min64(double x, double y) {
    if (std::isnan(x)) return y;
    if (std::isnan(y)) return x;
    if (x == 0 && y == 0) return (std::signbit(x) || std::signbit(y)) ? -0.0 : 0.0;
    return std::fmin(x, y);
}
static double Max64(double x, double y) {
    if (std::isnan(x)) return y;
    if (std::isnan(y)) return x;
    if (x == 0 && y == 0) return (std::signbit(x) && std::signbit(y)) ? -0.0 : 0.0;
    return std::fmax(x, y);
}

__attribute__((noinline)) static double Ref64(int f, double x, double y) {
    switch (f) {
    case 0: return std::sqrt(x);
    case 1: return std::fabs(x);
    case 2: return std::floor(x);
    case 3: return std::ceil(x);
    case 4: return std::trunc(x);
    case 5: return std::round(x);
    case 6: return std::sin(x);
    case 7: return std::cos(x);
    case 8: return std::tan(x);
    case 9: return std::asin(x);
    case 10: return std::acos(x);
    case 11: return std::atan(x);
    case 12: return std::exp(x);
    case 13: return std::exp2(x);
    case 14: return std::log(x);
    case 15: return std::log2(x);
    case 16: return std::log10(x);
    case 17: return Min64(x, y);
    case 18: return Max64(x, y);
    case 19: return std::fmod(x, y);
    case 20: return std::atan2(x, y);
    case 21: return (x == 1 || y == 0) ? 1.0 : std::pow(x, y);  // C Annex F, also for a signalling NaN
    case 22: return std::hypot(x, y);
    case 23: return std::copysign(x, y);
    case 24: return std::clamp(x, -std::fabs(y), std::fabs(y));
    case 25: return std::isnan(x) ? 1.0 : 0.0;
    case 26: return std::isinf(x) ? 1.0 : 0.0;
    case 27: return std::isfinite(x) ? 1.0 : 0.0;
    case 28: return std::nearbyint(x);
    case 29: return std::min(x, y);
    case 30: return std::max(x, y);
    case 31: return std::cbrt(x);
    case 32: return std::expm1(x);
    case 33: return std::log1p(x);
    case 34: return std::sinh(x);
    case 35: return std::cosh(x);
    case 36: return std::tanh(x);
    case 37: return std::asinh(x);
    case 38: return std::acosh(x);
    case 39: return std::atanh(x);
    case 40: return std::ldexp(x, Scale(y));
    case 41: return std::nextafter(x, y);
    case 42: return Mantissa(x);
    case 43: return std::fma(x, y, -(x * y));
    case 44: return std::fma(x, y, D(B(x) ^ (B(y) >> 3)));
    case 45: return std::erf(x);
    case 46: return std::erfc(x);
    case 47: return std::tgamma(x);
    case 48: return std::lgamma(std::fabs(x));  // LogGamma of |x| (fns.okay)
    }
    return 0;
}

__attribute__((noinline)) static float Ref32(int f, float x, float y) {
    switch (f) {
    case 0: return std::sqrt(x);
    case 1: return std::fabs(x);
    case 2: return std::floor(x);
    case 3: return std::ceil(x);
    case 4: return std::trunc(x);
    case 5: return std::round(x);
    case 6: return std::sin(x);
    case 7: return std::cos(x);
    case 8: return std::tan(x);
    case 9: return std::asin(x);
    case 10: return std::acos(x);
    case 11: return std::atan(x);
    case 12: return std::exp(x);
    case 13: return std::exp2(x);
    case 14: return std::log(x);
    case 15: return std::log2(x);
    case 16: return std::log10(x);
    case 17: return static_cast<float>(Min64(x, y));
    case 18: return static_cast<float>(Max64(x, y));
    case 19: return std::fmod(x, y);
    case 20: return std::atan2(x, y);
    case 21: return (x == 1 || y == 0) ? 1.0f : std::pow(x, y);  // C Annex F, also for a signalling NaN
    case 22: return (std::isinf(x) || std::isinf(y)) ? INFINITY : std::hypot(x, y);  // Annex F (glibc's hypotf: NaN for a signalling NaN)
    case 23: return std::copysign(x, y);
    case 24: return std::clamp(x, -std::fabs(y), std::fabs(y));
    case 25: return std::isnan(x) ? 1.0f : 0.0f;
    case 26: return std::isinf(x) ? 1.0f : 0.0f;
    case 27: return std::isfinite(x) ? 1.0f : 0.0f;
    case 28: return std::nearbyint(x);
    case 29: return std::min(x, y);
    case 30: return std::max(x, y);
    case 31: return std::cbrt(x);
    case 32: return std::expm1(x);
    case 33: return std::log1p(x);
    case 34: return std::sinh(x);
    case 35: return std::cosh(x);
    case 36: return std::tanh(x);
    case 37: return std::asinh(x);
    case 38: return std::acosh(x);
    case 39: return std::atanh(x);
    case 40: return std::ldexp(x, Scale(y));
    case 41: return std::nextafter(x, y);
    case 42: return Mantissa(x);
    case 43: return std::fma(x, y, -(x * y));
    case 44: return std::fma(x, y, F(BF(x) ^ (BF(y) >> 3)));
    case 45: return std::erf(x);
    case 46: return std::erfc(x);
    case 47: return std::tgamma(x);
    case 48: return std::lgamma(std::fabs(x));  // LogGamma of |x| (fns.okay)
    }
    return 0;
}

// A more precise value, for the true error of each side (only the functions that round). Long double for f64, double
// for f32.
static bool Precise(int f, long double x, long double y, long double& out) {
    switch (f) {
    case 6: out = sinl(x); return true;
    case 7: out = cosl(x); return true;
    case 8: out = tanl(x); return true;
    case 9: out = asinl(x); return true;
    case 10: out = acosl(x); return true;
    case 11: out = atanl(x); return true;
    case 12: out = expl(x); return true;
    case 13: out = exp2l(x); return true;
    case 14: out = logl(x); return true;
    case 15: out = log2l(x); return true;
    case 16: out = log10l(x); return true;
    case 20: out = atan2l(x, y); return true;
    case 21: out = powl(x, y); return true;
    case 22: out = hypotl(x, y); return true;
    case 31: out = cbrtl(x); return true;
    case 32: out = expm1l(x); return true;
    case 33: out = log1pl(x); return true;
    case 34: out = sinhl(x); return true;
    case 35: out = coshl(x); return true;
    case 36: out = tanhl(x); return true;
    case 37: out = asinhl(x); return true;
    case 38: out = acoshl(x); return true;
    case 39: out = atanhl(x); return true;
    case 45: out = erfl(x); return true;
    case 46: out = erfcl(x); return true;
    case 47: out = tgammal(x); return true;
    case 48: out = lgammal(fabsl(x)); return true;
    }
    return false;
}

// The distance in ulps between two finite values of one format (the bits as an ordered integer line, -0 = +0).
static long double UlpDiff(u64 a, u64 b, bool single) {
    const u64 sign = single ? 0x80000000ull : 0x8000000000000000ull;
    auto ord = [&](u64 v) -> __int128 { return (v & sign) ? -static_cast<__int128>(v & ~sign) : static_cast<__int128>(v); };
    __int128 d = ord(a) - ord(b);
    if (d < 0) d = -d;
    return static_cast<long double>(d);
}

static bool IsSpecial(u64 v, bool single) {
    if (single) {
        float f = F(v);
        return std::isnan(f) || std::isinf(f) || f == 0;
    }
    double d = D(v);
    return std::isnan(d) || std::isinf(d) || d == 0;
}

// |v - exact| in ulps of the format at exact.
static long double TrueErr(long double v, long double exact, bool single) {
    long double a = std::fabs(exact);
    long double ulp;
    if (single) {
        float r = static_cast<float>(a);
        if (std::isinf(r) || r == 0) return 0;
        ulp = static_cast<long double>(std::nextafter(r, INFINITY)) - r;
        if (static_cast<long double>(r) > a) ulp = r - static_cast<long double>(std::nextafter(r, 0.0f));
    } else {
        double r = static_cast<double>(a);
        if (std::isinf(r) || r == 0) return 0;
        ulp = static_cast<long double>(std::nextafter(r, INFINITY)) - r;
        if (static_cast<long double>(r) > a) ulp = r - static_cast<long double>(std::nextafter(r, 0.0));
    }
    return std::fabs(v - exact) / ulp;
}

// The generator of fns.okay (xorshift64*, Unit, Uniform), for the bench inputs.
struct Rng {
    u64 s = 0;
    explicit Rng(long long seed) { s = (static_cast<u64>(seed) * 2654435761ull) | 1; }
    u64 next() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 2685821657736338717ull;
    }
    double unit() { return static_cast<double>(static_cast<long long>(next() >> 11)) * 1.1102230246251565e-16; }
    double uniform(double lo, double hi) { return lo + (hi - lo) * unit(); }
};

static int Bench(int id, double lo, double hi, long long reps, long long seed) {
    Rng r(seed);
    static double xs[4096], ys[4096];
    static float xf[4096], yf[4096];
    for (int i = 0; i < 4096; ++i) {
        xs[i] = r.uniform(lo, hi);
        ys[i] = r.uniform(lo, hi);
        xf[i] = static_cast<float>(xs[i]);
        yf[i] = static_cast<float>(ys[i]);
    }
    u64 sink = 0;
    auto t0 = std::chrono::steady_clock::now();
    for (long long k = 0; k < reps; ++k)
        for (int i = 0; i < 4096; ++i)
            sink ^= id >= 64 ? BF(Ref32(id - 64, xf[i], yf[i])) : B(Ref64(id, xs[i], ys[i]));
    auto t1 = std::chrono::steady_clock::now();
    double ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / (static_cast<double>(reps) * 4096);
    std::printf("%.2f %llu\n", ns, static_cast<unsigned long long>(sink & 1));
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 7 && std::strcmp(argv[1], "--bench") == 0)
        return Bench(std::atoi(argv[2]), std::atof(argv[3]), std::atof(argv[4]), std::atoll(argv[5]), std::atoll(argv[6]));
    if (argc != 2) {
        std::fprintf(stderr, "usage: math_ref <id> < records | math_ref --bench <id> <lo> <hi> <reps> <seed>\n");
        return 64;
    }
    const int id = std::atoi(argv[1]);
    const bool single = id >= 64;
    const int f = id % 64;
    u64 rec[3];
    long long n = 0, differ = 0, over1 = 0, worse = 0, special = 0;
    long double maxUlp = 0, sumUlp = 0, trueOurs = 0, trueRef = 0;
    int shown = 0;
    u64 worstA = 0, worstB = 0;
    while (std::fread(rec, 8, 3, stdin) == 3) {
        ++n;
        u64 want;
        if (single) want = BF(Ref32(f, F(rec[0]), F(rec[1])));
        else want = B(Ref64(f, D(rec[0]), D(rec[1])));
        const u64 got = rec[2];
        const bool twoArgs = (f >= 17 && f <= 24) || f == 29 || f == 30 || (f >= 40 && f <= 44 && f != 42);
        if (f == 28) {  // the C library and the rule must agree (a check of the reference itself)
            const u64 rule = single ? BF(static_cast<float>(TiesToEvenRule(F(rec[0])))) : B(TiesToEvenRule(D(rec[0])));
            const bool ruleNan = single ? std::isnan(F(rule)) : std::isnan(D(rule));
            if (rule != want && !ruleNan) {
                std::fprintf(stderr, "  nearbyint and the ties-to-even rule differ at %016llx\n",
                             static_cast<unsigned long long>(rec[0]));
                return 1;
            }
        }
        const bool specialIn = IsSpecial(rec[0], single) || (twoArgs && IsSpecial(rec[1], single));
        const bool wantNan = single ? std::isnan(F(want)) : std::isnan(D(want));
        const bool gotNan = single ? std::isnan(F(got)) : std::isnan(D(got));
        bool bad = false;
        long double u = 0;
        if (wantNan || gotNan) {
            bad = wantNan != gotNan;
        } else if (specialIn) {
            bad = want != got;
        } else {
            const bool wantZero = IsSpecial(want, single) && !(single ? std::isinf(F(want)) : std::isinf(D(want)));
            const bool gotZero = IsSpecial(got, single) && !(single ? std::isinf(F(got)) : std::isinf(D(got)));
            if (wantZero && gotZero && want != got) bad = true;  // zeros of different signs
            else u = UlpDiff(want, got, single);
        }
        if (bad) {
            ++special;
            if (shown++ < 5)
                std::fprintf(stderr, "  special mismatch %s%s(%016llx, %016llx): got %016llx, <cmath> %016llx\n",
                             kNames[f], single ? "F32" : "", static_cast<unsigned long long>(rec[0]),
                             static_cast<unsigned long long>(rec[1]), static_cast<unsigned long long>(got),
                             static_cast<unsigned long long>(want));
            continue;
        }
        if (u > 0) ++differ;
        // bit for bit (NaN payloads: the first argument's, as std::min/max return it; C leaves the payload of Ldexp,
        // NextAfter and Frexp open, so there any NaN is right)
        if (Exact(f) && got != want && !(f >= 40 && wantNan && gotNan)) {
            ++special;
            if (shown++ < 5)
                std::fprintf(stderr, "  inexact %s%s(%016llx, %016llx): got %016llx, want %016llx\n", kNames[f],
                             single ? "F32" : "", static_cast<unsigned long long>(rec[0]),
                             static_cast<unsigned long long>(rec[1]), static_cast<unsigned long long>(got),
                             static_cast<unsigned long long>(want));
            continue;
        }
        // the true error of each side on this record, where a more precise function exists
        long double teOurs = -1, teRef = -1;
        {
            long double exact;
            long double x = single ? F(rec[0]) : D(rec[0]);
            long double y = single ? F(rec[1]) : D(rec[1]);
            bool have = Precise(f, x, y, exact);
            if (have && single) exact = static_cast<double>(Ref64(f, static_cast<double>(x), static_cast<double>(y)));
            long double g = single ? F(got) : D(got);
            long double w = single ? F(want) : D(want);
            if (have && std::isfinite(exact) && std::isfinite(g) && std::isfinite(w)) {
                teOurs = TrueErr(g, exact, single);
                teRef = TrueErr(w, exact, single);
                if (teOurs > trueOurs) {
                    trueOurs = teOurs;
                    worstA = rec[0];
                    worstB = rec[1];
                }
                trueRef = std::max(trueRef, teRef);
            }
        }
        if (u > 1) ++over1;
        // A failure: more than 1 ulp from <cmath>, unless okay.math is the closer one to the true value.
        if (u > 1 && !(teOurs >= 0 && teOurs <= teRef)) {
            ++worse;
            if (shown++ < 5)
                std::fprintf(stderr, "  %.0Lf ulps %s%s(%016llx, %016llx): got %016llx, <cmath> %016llx\n", u,
                             kNames[f], single ? "F32" : "", static_cast<unsigned long long>(rec[0]),
                             static_cast<unsigned long long>(rec[1]), static_cast<unsigned long long>(got),
                             static_cast<unsigned long long>(want));
        }
        maxUlp = std::max(maxUlp, u);
        sumUlp += u;
    }
    std::printf("%-11s %8lld  max %2.0Lf ulp  mean %.6Lf  differ %7lld  over1 %lld (ours worse %lld)  special %lld  "
                "true-err ours %.3Lf <cmath> %.3Lf\n",
                (std::string(kNames[f]) + (single ? "F32" : "")).c_str(), n, maxUlp, n ? sumUlp / n : 0.0L, differ,
                over1, worse, special, trueOurs, trueRef);
    if (std::getenv("MATH_REF_WORST"))
        std::fprintf(stderr, "  worst true error at (%016llx, %016llx)\n", static_cast<unsigned long long>(worstA),
                     static_cast<unsigned long long>(worstB));
    return (worse || special || n == 0) ? 1 : 0;
}
