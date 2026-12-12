// The standard library modules of the script VM (LANGUAGE_COMPLETENESS U-16, design note 178): `import okay.math`,
// `okay.text`, `okay.random`, `okay.time`, `okay.json` and `okay.log` in `okayscript script` give the same names as
// the native library (okayscript/okay/*.okay) with the same answers, for the parts a game script uses; `Set<T>()` is
// the prelude's set. Each function is a native named "okay.<module>.<Name>"; the module's value (what `import` binds)
// maps each name to it (BasicRuntime::library). A library object (a Rng, a DateTime, a Logger, a Set) is a map with
// "__lib": its type's native name, and its methods are the natives "<type>.<Method>" (BasicRuntime::LibraryMethod).
//
// The maths: the exact functions (Sqrt, Floor, Fma, Ldexp, ...) are the C++ standard library's <cmath>, which gives the
// same bits as okay.math (IEEE 754 rounds them correctly); the others are okay.math's own compiled code (design note
// 235: src/MathKernels.okay), so a script gives the bits a program gives. The generator is PCG32 with the native library's seeding, streams and ranges (okayscript/okay/random.okay, from
// O'Neill's PCG paper), so a seed gives the same numbers on both sides; the calendar is okay.time's (days from the
// civil date by the 400-year cycle). Written for this project from the native library's documented rules; no code of
// another project.
#include "StdlibShared.hpp"
#include "okayscript/Stdlib.hpp"
#include "okayscript/CoreBuiltins.hpp"
#include "okayscript/Dynamic.hpp"
#include "okayscript/detail/Support.hpp"
#include "okayscript/detail/Text.hpp"
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace okayscript {

namespace libmod {
namespace {

// ---- okay.math ---------------------------------------------------------------------------------------------------
// IEEE 754's minimumNumber / maximumNumber on doubles (a NaN is missing, -0 below +0), as okay.math's Min and Max.
double MinNumber(double x, double y, bool isMax) {
    if (x != x) return y;
    if (y != y) return x;
    if (x == y) return (std::signbit(x) != isMax) ? x : y;
    return (x < y) != isMax ? x : y;
}
// Min, Max and Clamp of numbers or texts (okay.math's `T: Ordered`): whole numbers keep their type.
V Order(Args& a, int which) {   // 0 Min, 1 Max, 2 Clamp
    const std::size_t n = which == 2 ? 3 : 2;
    bool text = true, real = false, f32 = true;
    for (std::size_t i = 0; i < n; ++i) {
        text = text && a[i].IsString();
        if (!a[i].IsString() && !a[i].IsNumber()) a.Fail("argument " + std::to_string(i + 1) + " must be a number or text");
        if (const okayscript::Real* r = a[i].RealPtr()) { real = true; f32 = f32 && r->kind == RealKind::F32; }
        else if (a[i].NumberPtr()) { real = true; f32 = false; }
    }
    if (text) {
        const std::string x = a[0].AsString(), lo = a[1].AsString();
        if (which == 0) return V{lo < x ? lo : x};
        if (which == 1) return V{x < lo ? lo : x};
        const std::string hi = a[2].AsString();
        return V{x < lo ? lo : (hi < x ? hi : x)};
    }
    for (std::size_t i = 0; i < n; ++i)
        if (a[i].IsString()) a.Fail("the arguments must all be numbers or all be text");
    if (real) {
        // a whole-number literal beside a float takes the float's type
        for (std::size_t i = 0; i < n; ++i) if (const Int64* p = a[i].IntValuePtr()) if (p->kind != IntKind::Lit) f32 = false;
        const double x = a[0].AsNumber(), y = a[1].AsNumber();
        if (which < 2) return Real(MinNumber(x, y, which == 1), f32);
        const double hi = a[2].AsNumber();
        return Real(x < y ? y : (x > hi ? hi : x), f32);
    }
    IntKind k = IntKind::I32;
    for (std::size_t i = 0; i < n; ++i) if (const Int64* p = a[i].IntValuePtr()) if (p->kind != IntKind::Lit && p->kind != IntKind::Legacy) k = p->kind;
    const bool u = IsUnsigned(k);
    auto less = [u](std::int64_t p, std::int64_t q) { return u ? (U64)p < (U64)q : p < q; };
    const std::int64_t x = IntArg(a, 0), y = IntArg(a, 1);
    std::int64_t r;
    if (which == 0) r = less(y, x) ? y : x;
    else if (which == 1) r = less(x, y) ? y : x;
    else { const std::int64_t hi = IntArg(a, 2); r = less(x, y) ? y : (less(hi, x) ? hi : x); }
    return Typed(r, k);
}

void InstallMath(Interpreter& in) {
    ModuleBuilder m{in, "math"};
    m.Const("PI", V::MakeReal(3.141592653589793, RealKind::F64));
    m.Const("TAU", V::MakeReal(6.283185307179586, RealKind::F64));
    m.Const("E", V::MakeReal(2.718281828459045, RealKind::F64));
    m.Const("INF", V::MakeReal(HUGE_VAL, RealKind::F64));
    m.Const("NAN", V::MakeReal(std::nan(""), RealKind::F64));
    // The exact ones (IEEE 754 rounds them correctly, so the C library and okay.math give the same bits): <cmath>.
    struct Unary { const char* name; double (*f)(double); };
    static const Unary unary[] = {
        {"Sqrt", [](double x) { return std::sqrt(x); }},   {"Floor", [](double x) { return std::floor(x); }},
        {"Ceil", [](double x) { return std::ceil(x); }},   {"Trunc", [](double x) { return std::trunc(x); }},
        {"Round", [](double x) { return std::round(x); }}, {"RoundEven", [](double x) { return std::nearbyint(x); }},
    };
    for (const Unary& u : unary) {
        double (*f)(double) = u.f;
        m.Fn(u.name, [f](Args& a) { bool f32 = false; const double x = FloatArg(a, 0, f32); return Real(f(x), f32); },
             Arity::Exactly(1));
    }
    // The others: okay.math's own compiled code (design note 235), so a script gives a program's bits (a float in
    // okay.math's float algorithm, not the double one rounded); a build without it stops with a message.
    static const char* const unaryNames[] = {
#define OKAYSCRIPT_NAME(N, C) #N,
        OKAYSCRIPT_MATH_KERNELS_1(OKAYSCRIPT_NAME)
    };
    static const char* const binaryNames[] = {OKAYSCRIPT_MATH_KERNELS_2(OKAYSCRIPT_NAME)};
#undef OKAYSCRIPT_NAME
    auto kernels = [](Args& a) -> const MathKernelTable& {
        const MathKernelTable* t = LinkedMathKernels();
        if (!t)
            a.Fail("okay.math's compiled code is not linked into this okayscript (a bootstrap build, made to compile it): "
                   "build okayscript with okayscript/native/build.sh or CMake");
        return *t;
    };
    for (std::size_t i = 0; i < sizeof unaryNames / sizeof unaryNames[0]; ++i) {
        m.Fn(unaryNames[i], [i, kernels](Args& a) {
            bool f32 = false;
            const double x = FloatArg(a, 0, f32);
            const MathKernelTable& t = kernels(a);
            return f32 ? Real((double)t.f1[i]((float)x), true) : Real(t.d1[i](x), false);
        }, Arity::Exactly(1));
    }
    for (std::size_t i = 0; i < sizeof binaryNames / sizeof binaryNames[0]; ++i) {
        m.Fn(binaryNames[i], [i, kernels](Args& a) {
            bool f1 = false, f2 = false;
            const double x = FloatArg(a, 0, f1), y = FloatArg(a, 1, f2);
            const MathKernelTable& t = kernels(a);
            return f1 && f2 ? Real((double)t.f2[i]((float)x, (float)y), true) : Real(t.d2[i](x, y), false);
        }, Arity::Exactly(2));
    }
    struct Binary { const char* name; double (*f)(double, double); };
    static const Binary binary[] = {
        {"Fmod", [](double x, double y) { return std::fmod(x, y); }},
        {"CopySign", [](double x, double y) { return std::copysign(x, y); }},
    };
    for (const Binary& b : binary) {
        double (*f)(double, double) = b.f;
        m.Fn(b.name, [f](Args& a) {
            bool f1 = false, f2 = false;
            const double x = FloatArg(a, 0, f1), y = FloatArg(a, 1, f2);
            return Real(f(x, y), f1 && f2);
        }, Arity::Exactly(2));
    }
    m.Fn("NextAfter", [](Args& a) {
        bool f1 = false, f2 = false;
        const double x = FloatArg(a, 0, f1), y = FloatArg(a, 1, f2);
        if (f1 && f2) return Real(std::nextafter((float)x, (float)y), true);
        return Real(std::nextafter(x, y), false);
    }, Arity::Exactly(2));
    m.Fn("Fma", [](Args& a) {
        bool f1 = false, f2 = false, f3 = false;
        const double x = FloatArg(a, 0, f1), y = FloatArg(a, 1, f2), z = FloatArg(a, 2, f3);
        if (f1 && f2 && f3) return Real(std::fma((float)x, (float)y, (float)z), true);
        return Real(std::fma(x, y, z), false);
    }, Arity::Exactly(3));
    m.Fn("Ldexp", [](Args& a) {
        bool f32 = false;
        const double x = FloatArg(a, 0, f32);
        std::int64_t n = IntArg(a, 1);
        n = n > 4000 ? 4000 : (n < -4000 ? -4000 : n);
        return f32 ? Real(std::ldexp((float)x, (int)n), true) : Real(std::ldexp(x, (int)n), false);
    }, Arity::Exactly(2));
    m.Fn("Frexp", [](Args& a) {   // x = m * 2^exponent, |m| in [0.5, 1); exponent 0 for zeros, infinities, NaN
        bool f32 = false;
        const double x = FloatArg(a, 0, f32);
        RefIn(a, 1);
        int e = 0;
        double r = x + x;
        if (std::isfinite(x) && x != 0.0) r = std::frexp(x, &e);
        return RefReturn(a, Real(r, f32), {{1, Long(e)}});
    }, Arity::Exactly(2));
    m.Fn("Abs", [](Args& a) {
        if (const okayscript::Real* r = a[0].RealPtr()) return Real(std::fabs(r->v), r->kind == RealKind::F32);
        const std::int64_t x = IntArg(a, 0);
        const IntKind k = KindOf(a[0]);
        if (IsUnsigned(k)) return Typed(x, k);
        if (x == (k == IntKind::I32 ? INT32_MIN : (k == IntKind::I16 ? INT16_MIN : (k == IntKind::I8 ? INT8_MIN : INT64_MIN))))
            throw PanicError(std::string("integer overflow in ") + (k == IntKind::I32 ? "int" : k == IntKind::I64 ? "long" : k == IntKind::I16 ? "short" : "signed char") + " negation", 0);
        return Typed(x < 0 ? -x : x, k);
    }, Arity::Exactly(1));
    m.Fn("IsNan", [](Args& a) { bool f = false; const double x = FloatArg(a, 0, f); return V{x != x}; }, Arity::Exactly(1));
    m.Fn("IsInf", [](Args& a) { bool f = false; return V{std::isinf(FloatArg(a, 0, f))}; }, Arity::Exactly(1));
    m.Fn("IsFinite", [](Args& a) { bool f = false; return V{std::isfinite(FloatArg(a, 0, f))}; }, Arity::Exactly(1));
    m.Fn("Min", [](Args& a) { return Order(a, 0); }, Arity::Exactly(2));
    m.Fn("Max", [](Args& a) { return Order(a, 1); }, Arity::Exactly(2));
    m.Fn("Clamp", [](Args& a) { return Order(a, 2); }, Arity::Exactly(3));
    // MinOrFirst / MaxOrFirst: the first argument unless the second is strictly before (after) it, so a NaN first stays
    // (design note 230)
    for (const bool max : {false, true}) {
        m.Fn(max ? "MaxOrFirst" : "MinOrFirst", [max](Args& a) {
            std::vector<V> two{max ? a[0] : a[1], max ? a[1] : a[0]};   // `x < y`: y replaces the first
            V lt = V{false};
            if (a[0].IsString() && a[1].IsString()) lt = V{two[0].AsString() < two[1].AsString()};
            else if (a[0].RealPtr() || a[1].RealPtr() || a[0].NumberPtr() || a[1].NumberPtr()) lt = V{two[0].AsNumber() < two[1].AsNumber()};
            else {
                const IntKind k = KindOf(a[0].IntValuePtr() && a[0].IntValuePtr()->kind != IntKind::Lit ? a[0] : a[1]);
                const std::int64_t x = IntArg(a, max ? 0 : 1), y = IntArg(a, max ? 1 : 0);
                lt = V{IsUnsigned(k) ? (U64)x < (U64)y : x < y};
            }
            return lt.AsBool() ? a[1] : a[0];
        }, Arity::Exactly(2));
    }
    // The checked and saturating whole-number operations (CheckedAdd .. CheckedDiv give a `T?`, None when the result
    // does not fit T or the divisor is 0; SaturatingAdd .. SaturatingMul the nearest end instead), with T the type of
    // the arguments; our own overflow tests (design note 230)
    enum Op { kAdd, kSub, kMul, kDiv };
    auto exact = [](Args& a, Op op, IntKind& k, std::int64_t& r) -> bool {   // false when it does not fit
        k = KindOf(a[0].IntValuePtr() && a[0].IntValuePtr()->kind != IntKind::Lit ? a[0] : a[1]);
        const detail::IntInfo info = detail::InfoOf(k);
        const std::int64_t x = IntArg(a, 0), y = IntArg(a, 1);
        if (!info.isSigned && info.bits == 64) {
            const U64 ux = (U64)x, uy = (U64)y;
            switch (op) {
                case kAdd: r = (std::int64_t)(ux + uy); return ux + uy >= ux;
                case kSub: r = (std::int64_t)(ux - uy); return ux >= uy;
                case kMul: r = (std::int64_t)(ux * uy); return ux == 0 || (ux * uy) / ux == uy;
                case kDiv: if (uy == 0) return false; r = (std::int64_t)(ux / uy); return true;
            }
        }
        if (info.bits == 64) {
            const std::int64_t lo = INT64_MIN, hi = INT64_MAX;
            switch (op) {
                case kAdd: if ((y > 0 && x > hi - y) || (y < 0 && x < lo - y)) return false; r = x + y; return true;
                case kSub: if ((y < 0 && x > hi + y) || (y > 0 && x < lo + y)) return false; r = x - y; return true;
                case kMul:
                    if (x != 0 && y != 0) {
                        if (x == -1) { if (y == lo) return false; r = -y; return true; }
                        if (y == -1) { if (x == lo) return false; r = -x; return true; }
                        const std::int64_t p = (std::int64_t)((U64)x * (U64)y);
                        if (p / y != x) return false;
                        r = p;
                        return true;
                    }
                    r = 0;
                    return true;
                case kDiv: if (y == 0 || (x == lo && y == -1)) return false; r = x / y; return true;
            }
        }
        // 32 bits or fewer: exact in 64 bits, then the type's range
        std::int64_t v = 0;
        switch (op) {
            case kAdd: v = x + y; break;
            case kSub: v = x - y; break;
            case kMul: v = x * y; break;
            case kDiv: if (y == 0) return false; v = x / y; break;
        }
        const std::int64_t lo = info.isSigned ? -(std::int64_t(1) << (info.bits - 1)) : 0;
        const std::int64_t hi = info.isSigned ? (std::int64_t(1) << (info.bits - 1)) - 1 : (std::int64_t(1) << info.bits) - 1;
        r = v;
        return v >= lo && v <= hi;
    };
    // MinValue<T>(), MaxValue<T>() and Narrow<To>(x) (design note 240): the type written comes as the first argument
    auto wholeType = [](Args& a, const std::string& fn, const char* param, std::size_t values) -> IntKind {
        if (a.Size() != values + 1 || !a[0].IsString())
            throw RuntimeError("error OS2053: cannot tell what `" + std::string(param) + "` is for `" + fn + "`: write " + fn +
                               "<" + param + ">(" + (values ? ".." : "") + ")", 0);
        switch (TypeKind(a[0].AsString()) & 0x0F) {
            case KI8: return IntKind::I8; case KI16: return IntKind::I16; case KI32: return IntKind::I32;
            case KI64: return IntKind::I64; case KU8: return IntKind::U8; case KU16: return IntKind::U16;
            case KU32: return IntKind::U32; case KU64: return IntKind::U64;
            default: throw RuntimeError("error OS2062: " + a[0].AsString() + " does not implement math.Integer, which " + fn +
                                        " needs of `" + param + "`", 0);
        }
    };
    for (const bool max : {false, true})
        m.Fn(max ? "MaxValue" : "MinValue", [max, wholeType](Args& a) {
            const IntKind k = wholeType(a, max ? "MaxValue" : "MinValue", "T", 0);
            return detail::MakeTypedInt(max ? detail::MaxOf(k) : detail::MinOf(k), k);
        }, Arity::Between(0, 1));
    // Narrow<To>(x): x as To when To has that value, else None (never the low bits)
    m.Fn("Narrow", [wholeType](Args& a) {
        const IntKind k = wholeType(a, "Narrow", "To", 1);
        const Int64* x = a[1].IntValuePtr();
        if (!x) a.Fail("argument 1 must be a whole number, got " + std::string(detail::ValueKindName(a[1])));
        const detail::Wide w = x->kind == IntKind::U64 ? (detail::Wide)(U64)x->v : (detail::Wide)x->v;
        if (!detail::Fits(w, k)) return MakeOptional<V>(nullptr);
        const V v = detail::MakeTypedInt(w, k);
        return MakeOptional<V>(&v);
    }, Arity::Between(1, 2));
    const std::pair<const char*, Op> kOps[] = {{"Add", kAdd}, {"Sub", kSub}, {"Mul", kMul}, {"Div", kDiv}};
    for (const auto& o : kOps) {
        const Op op = o.second;
        m.Fn(std::string("Checked") + o.first, [exact, op](Args& a) {
            IntKind k;
            std::int64_t r = 0;
            if (!exact(a, op, k, r)) return MakeOptional<V>(nullptr);
            const V v = Typed(r, k);
            return MakeOptional<V>(&v);
        }, Arity::Exactly(2));
        // AddOverflows .. DivOverflows: whether the exact result is no value of T (a divisor of 0 too), as the
        // compiler's own tests (design note 240)
        m.Fn(std::string(o.first) + "Overflows", [exact, op](Args& a) {
            IntKind k;
            std::int64_t r = 0;
            return V{!exact(a, op, k, r)};
        }, Arity::Exactly(2));
        if (op == kDiv) continue;
        m.Fn(std::string("Saturating") + o.first, [exact, op](Args& a) {
            IntKind k;
            std::int64_t r = 0;
            if (exact(a, op, k, r)) return Typed(r, k);
            const detail::IntInfo info = detail::InfoOf(k);
            const std::int64_t x = IntArg(a, 0), y = IntArg(a, 1);
            const std::int64_t lo = !info.isSigned ? 0 : info.bits == 64 ? INT64_MIN : -(std::int64_t(1) << (info.bits - 1));
            const std::int64_t hi = !info.isSigned ? (info.bits == 64 ? -1 : (std::int64_t(1) << info.bits) - 1)
                                                   : info.bits == 64 ? INT64_MAX : (std::int64_t(1) << (info.bits - 1)) - 1;
            const bool yNeg = info.isSigned && y < 0, xNeg = info.isSigned && x < 0;
            bool toMin = false;
            if (op == kAdd) toMin = yNeg;
            else if (op == kSub) toMin = !yNeg;
            else toMin = xNeg != yNeg;
            return Typed(toMin ? lo : hi, k);
        }, Arity::Exactly(2));
    }
}

// ---- okay.text (the prelude's text tools; also methods of text: s.CountOf(t)) ------------------------------------
bool SpaceByte(unsigned char c) { return c == 32 || (c >= 9 && c <= 13); }
std::int64_t FindLast(const std::string& s, const std::string& t) {
    if (t.size() > s.size()) return -1;
    const std::size_t at = s.rfind(t);
    return at == std::string::npos ? -1 : (std::int64_t)at;
}
// The pieces between the separators (okay.text's Pieces): "a,,b" gives "a", "" and "b"; an empty separator gives the
// text; Lines splits at "\n", drops a "\r" before it, and has no last empty line after a final "\n".
V Pieces(const std::string& s, const std::string& sep, bool lines) {
    V out = V::MakeArray();
    auto& xs = *out.AsArray();
    auto add = [&](std::string piece) {
        if (lines && !piece.empty() && piece.back() == '\r') piece.pop_back();
        xs.push_back(V{piece});
    };
    if (lines && s.empty()) return out;
    std::size_t from = 0;
    while (true) {
        const std::size_t at = sep.empty() ? std::string::npos : s.find(sep, from);
        if (at == std::string::npos) {
            if (!(lines && from == s.size() && from > 0)) add(s.substr(from));
            break;
        }
        add(s.substr(from, at - from));
        from = at + sep.size();
    }
    return out;
}

// okay.text's ParseI64: an optional sign and the digits 0-9, within a long.
bool ParseWhole(const std::string& s, std::int64_t& out) {
    std::size_t i = 0;
    bool negative = false;
    if (!s.empty() && (s[0] == '-' || s[0] == '+')) { negative = s[0] == '-'; i = 1; }
    if (i == s.size()) return false;
    const U64 limit = negative ? 9223372036854775808ull : 9223372036854775807ull;
    U64 v = 0;
    for (; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        const U64 d = (U64)(s[i] - '0');
        if (v > (limit - d) / 10) return false;
        v = v * 10 + d;
    }
    out = negative ? (std::int64_t)(0 - v) : (std::int64_t)v;
    return true;
}
// okay.text's ParseF64Status: 0 a number, 1 not a number (the form okay.text reads: an optional sign, digits with an
// optional point, an optional exponent; at least one digit), 2 out of range (strtod's ERANGE, which is what the
// native rule was written to match). The C library's strtod rounds correctly, as okay.text does.
int ReadDecimalText(const std::string& s, double& out, bool single = false) {
    std::size_t i = 0, digits = 0;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') { ++i; ++digits; }
    if (i < s.size() && s[i] == '.') { ++i; while (i < s.size() && s[i] >= '0' && s[i] <= '9') { ++i; ++digits; } }
    if (digits == 0) return 1;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
        if (i == s.size()) return 1;
        for (; i < s.size(); ++i) if (s[i] < '0' || s[i] > '9') return 1;
    }
    if (i != s.size()) return 1;
    errno = 0;
    out = single ? (double)std::strtof(s.c_str(), nullptr) : std::strtod(s.c_str(), nullptr);
    return errno == ERANGE ? 2 : 0;
}
const std::vector<std::string> kParseError = {"NotANumber", "OutOfRange"};
// A `char` argument (a code point, or one character of text) as its UTF-8 text.
std::string FillChar(Args& a, std::size_t i) {
    if (a[i].IsString()) return a.String(i);
    return detail::Utf8Encode((std::uint32_t)IntArg(a, i));
}

// C's strtol on the start of s (okay.text's ReadWholePrefix): white space, a sign, `0x`/`0b` where the base allows it
// (base 0 picks it from the text), the longest run of digits; the bytes used (0 when there is no digit); `over` when
// the digits do not fit 64 bits; status 1 for a base outside 0 and 2..36.
U64 ReadWholePrefix(const std::string& s, U64 base, bool& negative, U64& v, bool& over, int& status) {
    negative = over = false;
    v = 0;
    status = 0;
    if (base == 1 || base > 36) { status = 1; return 0; }
    auto digit = [](unsigned char c) -> U64 {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : 99;
    };
    std::size_t i = 0;
    while (i < s.size() && SpaceByte((unsigned char)s[i])) ++i;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) { negative = s[i] == '-'; ++i; }
    if (i + 2 < s.size() && s[i] == '0') {
        const char mark = s[i + 1];
        if ((mark == 'x' || mark == 'X') && (base == 0 || base == 16) && digit((unsigned char)s[i + 2]) < 16) { base = 16; i += 2; }
        else if ((mark == 'b' || mark == 'B') && (base == 0 || base == 2) && digit((unsigned char)s[i + 2]) < 2) { base = 2; i += 2; }
    }
    if (base == 0) base = i < s.size() && s[i] == '0' ? 8 : 10;
    const std::size_t start = i;
    const U64 most = ~(U64)0 / base;
    for (; i < s.size(); ++i) {
        const U64 d = digit((unsigned char)s[i]);
        if (d >= base) break;
        if (over) continue;
        if (v > most || (v == most && d > ~(U64)0 - most * base)) over = true;
        else v = v * base + d;
    }
    if (i == start) { negative = false; return 0; }
    return i;
}
// A `char` argument as its code point (one character of text too); a `char` result.
std::uint32_t CharArg(Args& a, std::size_t i) {
    if (i < a.Size() && a[i].IsString()) { std::uint32_t cp = 0; detail::ReadUtf8Char(a.String(i), 0, cp); return cp; }
    return (std::uint32_t)IntArg(a, i);
}
V CharValue(std::uint32_t cp) { return Typed((std::int64_t)cp, IntKind::Char); }

void InstallText(Interpreter& in) {
    ModuleBuilder m{in, "text"};
    m.Const("ParseError", EnumConst("ParseError", kParseError));
    m.Fn("ParseLong", [](Args& a) {
        const std::string s = a.String(0);
        std::int64_t v = 0;
        if (ParseWhole(s, v)) return Long(v);
        std::size_t i = !s.empty() && (s[0] == '-' || s[0] == '+') ? 1 : 0;
        if (i == s.size()) ThrowCase("ParseError", kParseError, 0);
        for (; i < s.size(); ++i) if (s[i] < '0' || s[i] > '9') ThrowCase("ParseError", kParseError, 0);
        ThrowCase("ParseError", kParseError, 1);
    }, Arity::Exactly(1));
    m.Fn("ParseDouble", [](Args& a) {
        double v = 0;
        const int status = ReadDecimalText(a.String(0), v);
        if (status != 0) ThrowCase("ParseError", kParseError, (std::size_t)status - 1);
        return Real(v, false);
    }, Arity::Exactly(1));
    m.Fn("ParseHex", [](Args& a) {
        const std::string s = a.String(0);
        if (s.empty()) ThrowCase("ParseError", kParseError, 0);
        U64 v = 0;
        for (char c : s) {
            const int d = detail::HexDigit(c);
            if (d < 0) ThrowCase("ParseError", kParseError, 0);
            if ((v >> 60) != 0) ThrowCase("ParseError", kParseError, 1);
            v = (v << 4) | (U64)d;
        }
        return ULong(v);
    }, Arity::Exactly(1));
    m.Fn("ParseI64", [](Args& a) {
        V out = RefIn(a, 1);
        std::int64_t v = 0;
        const bool ok = ParseWhole(a.String(0), v);
        return RefReturn(a, V{ok}, {{1, ok ? Long(v) : out}});
    }, Arity::Exactly(2));
    m.Fn("ParseF64", [](Args& a) {
        V out = RefIn(a, 1);
        double v = 0;
        const int status = ReadDecimalText(a.String(0), v);
        return RefReturn(a, V{status != 1}, {{1, status != 1 ? Real(v, false) : out}});
    }, Arity::Exactly(2));
    // ParseF64Status, ParseF32Status and ParseF32 (0 a number, 1 not a number: out unchanged, 2 out of range), and the
    // prefix readers ReadF64Prefix, ReadF32Prefix (C's strtod and strtof: the C library rounds correctly, as okay.text
    // does; checked against it by interop/strtod_prefix), ReadI64Prefix and ReadU64Prefix (design note 222)
    m.Fn("ParseF64Status", [](Args& a) {
        V out = RefIn(a, 1);
        double v = 0;
        const int status = ReadDecimalText(a.String(0), v);
        return RefReturn(a, Int(status), {{1, status != 1 ? Real(v, false) : out}});
    }, Arity::Exactly(2));
    for (const bool flag : {false, true}) {
        m.Fn(flag ? "ParseF32" : "ParseF32Status", [flag](Args& a) {
            V out = RefIn(a, 1);
            double v = 0;
            const int status = ReadDecimalText(a.String(0), v, true);
            return RefReturn(a, flag ? V{status != 1} : Int(status), {{1, status != 1 ? Real(v, true) : out}});
        }, Arity::Exactly(2));
    }
    for (const bool single : {false, true}) {
        m.Fn(single ? "ReadF32Prefix" : "ReadF64Prefix", [single](Args& a) {
            RefIn(a, 1);
            RefIn(a, 2);
            const std::string s = a.String(0);
            char* end = nullptr;
            errno = 0;
            const double v = single ? (double)std::strtof(s.c_str(), &end) : std::strtod(s.c_str(), &end);
            const int status = errno == ERANGE ? 2 : 0;
            return RefReturn(a, ULong((U64)(end - s.c_str())), {{1, Real(v, single)}, {2, Int(status)}});
        }, Arity::Exactly(3));
    }
    for (const bool isUnsigned : {false, true}) {
        m.Fn(isUnsigned ? "ReadU64Prefix" : "ReadI64Prefix", [isUnsigned](Args& a) {
            RefIn(a, 1);
            RefIn(a, 2);
            bool negative = false, over = false;
            int status = 0;
            U64 v = 0;
            const U64 used = ReadWholePrefix(a.String(0), (U64)IntOr(a, 3, 10), negative, v, over, status);
            if (isUnsigned) {
                if (over) { v = ~(U64)0; status = 2; }
                else if (negative) v = 0 - v;
                return RefReturn(a, ULong(used), {{1, ULong(v)}, {2, Int(status)}});
            }
            const U64 limit = negative ? 9223372036854775808ull : 9223372036854775807ull;
            if (over || v > limit) { v = limit; status = 2; }
            return RefReturn(a, ULong(used), {{1, Long(negative ? (std::int64_t)(0 - v) : (std::int64_t)v)}, {2, Int(status)}});
        }, Arity::Between(3, 4));
    }
    // The UTF-8 functions (as the text methods; design note 222): ByteRange, IsValidUtf8, Chars, AppendUtf16
    m.Fn("ByteRange", [](Args& a) {
        return V{detail::TextSlice(a.String(0), (long long)IntArg(a, 1), (long long)IntArg(a, 2), false)};
    }, Arity::Exactly(3));
    m.Fn("IsValidUtf8", [](Args& a) { return V{detail::ValidUtf8Text(a.String(0))}; }, Arity::Exactly(1));
    m.Fn("Chars", [](Args& a) {
        V out = detail::Utf8Chars<V>(a.String(0));
        out.AsArray()->itemKind = KChar;
        return out;
    }, Arity::Exactly(1));
    m.Fn("AppendUtf16", [](Args& a) {
        V out = RefIn(a, 0);
        auto units = out.AsArray();
        if (!units) a.Fail("argument 1 must be a List<unsigned short>");
        const std::string s = a.String(1);
        std::uint32_t cp = 0;
        for (std::size_t i = 0, n = 0; (n = detail::ReadUtf8Char(s, i, cp)) != 0; i += n) {
            if (cp == 0xFFFD && !(n == 3 && (unsigned char)s[i] == 0xEF)) return RefReturn(a, V{false}, {{0, out}});
            auto unit = [](std::uint32_t u) { return Typed((std::int64_t)u, IntKind::U16); };
            if (cp < 0x10000) units->push_back(unit(cp));
            else { units->push_back(unit(0xD800 + ((cp - 0x10000) >> 10))); units->push_back(unit(0xDC00 + ((cp - 0x10000) & 1023))); }
        }
        return RefReturn(a, V{true}, {{0, out}});
    }, Arity::Exactly(2));
    // The ASCII character classes and conversions (code points 0..127; every other character is in none of them)
    const std::vector<std::pair<const char*, bool (*)(std::uint32_t)>> kClasses = {
        {"IsAscii", [](std::uint32_t c) { return c < 128; }},
        {"IsDigit", [](std::uint32_t c) { return c >= '0' && c <= '9'; }},
        {"IsUpper", [](std::uint32_t c) { return c >= 'A' && c <= 'Z'; }},
        {"IsLower", [](std::uint32_t c) { return c >= 'a' && c <= 'z'; }},
        {"IsLetter", [](std::uint32_t c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; }},
        {"IsLetterOrDigit", [](std::uint32_t c) { return ((c | 32) >= 'a' && (c | 32) <= 'z') || (c >= '0' && c <= '9'); }},
        {"IsHexDigit", [](std::uint32_t c) { return c < 128 && detail::HexDigit((char)c) >= 0; }},
        {"IsSpace", [](std::uint32_t c) { return c == 32 || (c >= 9 && c <= 13); }},
        {"IsControl", [](std::uint32_t c) { return c < 32 || c == 127; }},
        {"IsPunctuation", [](std::uint32_t c) {
            return c > 32 && c < 127 && !(((c | 32) >= 'a' && (c | 32) <= 'z') || (c >= '0' && c <= '9'));
        }}};
    for (const auto& k : kClasses) {
        bool (*test)(std::uint32_t) = k.second;
        m.Fn(k.first, [test](Args& a) { return V{test(CharArg(a, 0))}; }, Arity::Exactly(1));
    }
    m.Fn("UpperChar", [](Args& a) { const std::uint32_t c = CharArg(a, 0); return CharValue(c >= 'a' && c <= 'z' ? c - 32 : c); }, Arity::Exactly(1));
    m.Fn("LowerChar", [](Args& a) { const std::uint32_t c = CharArg(a, 0); return CharValue(c >= 'A' && c <= 'Z' ? c + 32 : c); }, Arity::Exactly(1));
    m.Fn("DigitOf", [](Args& a) { const std::uint32_t c = CharArg(a, 0); return Int(c >= '0' && c <= '9' ? (std::int64_t)(c - '0') : -1); }, Arity::Exactly(1));
    m.Fn("HexDigitOf", [](Args& a) { const std::uint32_t c = CharArg(a, 0); return Int(c < 128 ? detail::HexDigit((char)c) : -1); }, Arity::Exactly(1));
    // HexDecode(text, ref out) and PercentDecode(text, ref out, plusIsSpace = false, keepBad = false): the bytes added to
    // out; false, and out as it was, for broken text (okay.text's strict rules, not the lenient hex_decode and
    // url_decode); with keepBad a '%' without two hex digits is kept as it is (WHATWG URL's percent-decode), as natively
    m.Fn("HexDecode", [](Args& a) {
        V out = RefIn(a, 1);
        const std::string t = a.String(0);
        std::string got;
        const bool ok = detail::HexDecode(t, got);
        return RefReturn(a, V{ok}, {{1, ok ? V{out.AsString() + got} : out}});
    }, Arity::Exactly(2));
    m.Fn("PercentDecode", [](Args& a) {
        V out = RefIn(a, 1);
        const std::string t = a.String(0);
        const bool plus = a.Size() > 2 && a.Bool(2);
        const bool keepBad = a.Size() > 3 && a.Bool(3);
        std::string got;
        bool ok = true;
        for (std::size_t i = 0; ok && i < t.size();) {
            const char c = t[i];
            if (c == '%') {
                const int hi = i + 2 < t.size() ? detail::HexDigit(t[i + 1]) : -1, lo = i + 2 < t.size() ? detail::HexDigit(t[i + 2]) : -1;
                if (hi < 0 || lo < 0) {
                    if (!keepBad) { ok = false; break; }
                    got += c;
                    ++i;
                    continue;
                }
                got += (char)(hi * 16 + lo);
                i += 3;
                continue;
            }
            got += c == '+' && plus ? ' ' : c;
            ++i;
        }
        return RefReturn(a, V{ok}, {{1, ok ? V{out.AsString() + got} : out}});
    }, Arity::Between(2, 4));
    auto S = [](Args& a, std::size_t i) { return a.String(i); };
    m.Fn("Find", [S](Args& a) { const std::size_t at = S(a, 0).find(S(a, 1)); return Long(at == std::string::npos ? -1 : (std::int64_t)at); }, Arity::Exactly(2));
    m.Fn("FindLast", [S](Args& a) { return Long(FindLast(S(a, 0), S(a, 1))); }, Arity::Exactly(2));
    m.Fn("Contains", [S](Args& a) { return V{S(a, 0).find(S(a, 1)) != std::string::npos}; }, Arity::Exactly(2));
    m.Fn("StartsWith", [S](Args& a) { const std::string s = S(a, 0), t = S(a, 1); return V{s.compare(0, t.size(), t) == 0 && s.size() >= t.size()}; }, Arity::Exactly(2));
    m.Fn("EndsWith", [S](Args& a) { const std::string s = S(a, 0), t = S(a, 1); return V{s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0}; }, Arity::Exactly(2));
    m.Fn("CountOf", [S](Args& a) {
        const std::string s = S(a, 0), t = S(a, 1);
        U64 n = 0;
        if (!t.empty()) for (std::size_t at = s.find(t); at != std::string::npos; at = s.find(t, at + t.size())) ++n;
        return ULong(n);
    }, Arity::Exactly(2));
    m.Fn("TrimStart", [S](Args& a) { const std::string s = S(a, 0); std::size_t i = 0; while (i < s.size() && SpaceByte((unsigned char)s[i])) ++i; return V{s.substr(i)}; }, Arity::Exactly(1));
    m.Fn("TrimEnd", [S](Args& a) { const std::string s = S(a, 0); std::size_t n = s.size(); while (n > 0 && SpaceByte((unsigned char)s[n - 1])) --n; return V{s.substr(0, n)}; }, Arity::Exactly(1));
    m.Fn("Trim", [S](Args& a) {
        const std::string s = S(a, 0);
        std::size_t i = 0, n = s.size();
        while (i < n && SpaceByte((unsigned char)s[i])) ++i;
        while (n > i && SpaceByte((unsigned char)s[n - 1])) --n;
        return V{s.substr(i, n - i)};
    }, Arity::Exactly(1));
    m.Fn("Split", [S](Args& a) { return Pieces(S(a, 0), S(a, 1), false); }, Arity::Exactly(2));
    m.Fn("Lines", [S](Args& a) { return Pieces(S(a, 0), "\n", true); }, Arity::Exactly(1));
    m.Fn("Replace", [S](Args& a) {
        const std::string s = S(a, 0), from = S(a, 1), to = S(a, 2);
        if (from.empty()) return V{s};
        std::string out;
        std::size_t at = 0;
        for (std::size_t f = s.find(from); f != std::string::npos; f = s.find(from, at)) { out.append(s, at, f - at); out += to; at = f + from.size(); }
        out.append(s, at, std::string::npos);
        return V{out};
    }, Arity::Exactly(3));
    m.Fn("Repeat", [S](Args& a) {
        const std::string s = S(a, 0);
        const std::int64_t n = IntArg(a, 1);
        if (n < 0) a.Fail("a count below 0");
        detail::CheckTextLength(s.size() * (std::size_t)n);
        std::string out;
        for (std::int64_t i = 0; i < n; ++i) out += s;
        return V{out};
    }, Arity::Exactly(2));
    m.Fn("ToUpper", [S](Args& a) { std::string s = S(a, 0); for (char& c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 32); return V{s}; }, Arity::Exactly(1));
    m.Fn("ToLower", [S](Args& a) { std::string s = S(a, 0); for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return V{s}; }, Arity::Exactly(1));
    m.Fn("CharCount", [S](Args& a) { return ULong(detail::Utf8Decode(S(a, 0)).size()); }, Arity::Exactly(1));
    // AlignLeft/AlignRight/AlignCenter(s, width, fill = ' ') and GroupDigits(n, separator = ','): okay.text's rules
    // (design note 184; a width in characters, text at least as wide comes back as it is)
    auto align = [S](int where) {
        return [S, where](Args& a) {
            const std::string s = S(a, 0);
            const std::int64_t width = IntArg(a, 1);
            const std::string fill = a.Size() > 2 ? FillChar(a, 2) : std::string(" ");
            const std::int64_t have = (std::int64_t)detail::Utf8Decode(s).size();
            if (have >= width) return V{s};
            const std::int64_t pad = width - have, before = where == 1 ? pad : where == 2 ? pad / 2 : 0;
            std::string out;
            for (std::int64_t i = 0; i < before; ++i) out += fill;
            out += s;
            for (std::int64_t i = before; i < pad; ++i) out += fill;
            return V{out};
        };
    };
    m.Fn("AlignLeft", align(0), Arity::Between(2, 3));
    m.Fn("AlignRight", align(1), Arity::Between(2, 3));
    m.Fn("AlignCenter", align(2), Arity::Between(2, 3));
    m.Fn("GroupDigits", [](Args& a) {
        const std::int64_t n = IntArg(a, 0);
        const std::string sep = a.Size() > 1 ? FillChar(a, 1) : std::string(",");
        const U64 v = n < 0 ? 0 - (U64)n : (U64)n;
        const std::string d = std::to_string(v);
        std::string out = n < 0 ? "-" : "";
        for (std::size_t i = 0; i < d.size(); ++i) {
            if (i > 0 && (d.size() - i) % 3 == 0) out += sep;
            out += d[i];
        }
        return V{out};
    }, Arity::Between(1, 2));
    // `s.AsStr()` and `s.Copy()` of a string: the text itself (a script's text is one type, design note 182)
    in.Define("okay.text.AsStr", [S](Args& a) { return V{S(a, 0)}; }, Arity::Exactly(1));
    in.Define("okay.text.Copy", [S](Args& a) { return V{S(a, 0)}; }, Arity::Exactly(1));
    m.Fn("HexEncode", [S](Args& a) {
        std::string h = detail::HexEncode(S(a, 0));
        if (a.Size() > 1 && a.Bool(1)) for (char& c : h) if (c >= 'a' && c <= 'f') c = (char)(c - 32);
        return V{h};
    }, Arity::Between(1, 2));
    m.Fn("PercentEncode", [S](Args& a) {
        const std::string s = S(a, 0);
        const bool plus = a.Size() > 1 && a.Bool(1);
        static const char* d = "0123456789ABCDEF";
        std::string out;
        for (unsigned char c : s) {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~') out += (char)c;
            else if (plus && c == ' ') out += '+';
            else { out += '%'; out += d[c >> 4]; out += d[c & 15]; }
        }
        return V{out};
    }, Arity::Between(1, 2));
}

// ---- okay.random: Rng, PCG32 as okayscript/okay/random.okay has it ------------------------------------------------
constexpr const char* kRng = "okay.random.Rng";
constexpr U64 kMult = 6364136223846793005ull;   // dup-allow: PCG32 as the native okay.random has it (the VM must give its numbers; okayscript_lang may not use the engine's okay::Random)
constexpr U64 kGolden = 0x9E3779B97F4A7C15ull;  // dup-allow: the native okay.random's constant, which the VM must use to give the same numbers
struct Pcg {
    U64 state = 0, inc = 1, seed = 0, stream = 0;
    std::uint32_t Next32() {
        const U64 old = state;
        state = old * kMult + inc;
        const std::uint32_t x = (std::uint32_t)(((old >> 18) ^ old) >> 27);
        const std::uint32_t rot = (std::uint32_t)(old >> 59);
        return (x >> rot) | (x << ((0u - rot) & 31));
    }
    U64 Next64() { const U64 hi = Next32(); return (hi << 32) | Next32(); }
    void Seed(U64 s, U64 st) { seed = s; stream = st; state = 0; inc = (st << 1) | 1; Next32(); state += s; Next32(); }
    float Value() { return (float)(Next32() >> 8) * 0.000000059604644775390625f; }
    double ValueDouble() { return (double)(Next64() >> 11) * 0.00000000000000011102230246251565404236316680908203125; }
    std::uint32_t Below(std::uint32_t n) {
        if (n <= 1) return 0;
        const std::uint32_t threshold = (0u - n) % n;
        for (;;) { const std::uint32_t r = Next32(); if (r >= threshold) return r % n; }
    }
    U64 Below64(U64 n) {
        if (n <= 1) return 0;
        const U64 threshold = (0ull - n) % n;
        for (;;) { const U64 r = Next64(); if (r >= threshold) return r % n; }
    }
};
U64 Mix(U64 z) {   // okay.hash's Mix (the SplitMix64 finalizer)
    z += kGolden;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;   // dup-allow: okay.hash's Mix, which okay.random's Fork uses; the VM must give the same streams
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
Pcg Load(const Value::MapRef& m) {
    Pcg p;
    p.state = (U64)FieldInt(m, "state"); p.inc = (U64)FieldInt(m, "inc");
    p.seed = (U64)FieldInt(m, "seed"); p.stream = (U64)FieldInt(m, "stream");
    return p;
}
void Store(const Value::MapRef& m, const Pcg& p) {
    (*m)["state"] = ULong(p.state); (*m)["inc"] = ULong(p.inc);
    (*m)["seed"] = ULong(p.seed); (*m)["stream"] = ULong(p.stream);
}
V MakeRng(U64 seed, U64 stream) {
    V o = Object(kRng, true);
    Pcg p;
    p.Seed(seed, stream);
    Store(o.AsMap(), p);
    return o;
}
V Fork(const Pcg& p, U64 id) {
    return MakeRng(Mix(p.seed ^ Mix(id + kGolden)), Mix(p.stream * 0xD1342543DE82EF95ull + id + 1));
}

void InstallRandom(Interpreter& in) {
    ModuleBuilder m{in, "random"};
    m.Const("STATE_TEXT_LENGTH", V::Int(73, IntKind::U64));
    m.Fn("Rng", [](Args& a) { return MakeRng((U64)IntArg(a, 0), (U64)IntOr(a, 1, 0)); }, Arity::Between(1, 2));
    const std::string T = kRng;
    // A method that draws: the generator is read from the object, used, and written back.
    auto draw = [&m, T](const char* name, std::function<V(Pcg&, Args&)> f, Arity arity) {
        m.Method(T, name, [f](Args& a) {
            auto self = Self(a, kRng);
            Pcg p = Load(self);
            V r = f(p, a);
            Store(self, p);
            return r;
        }, arity);
    };
    draw("Seed", [](Pcg& p, Args& a) { p.Seed((U64)IntArg(a, 1), (U64)IntOr(a, 2, 0)); return V{}; }, Arity::Between(2, 3));
    draw("NextUInt32", [](Pcg& p, Args&) { return UInt(p.Next32()); }, Arity::Exactly(1));
    draw("NextUInt64", [](Pcg& p, Args&) { return ULong(p.Next64()); }, Arity::Exactly(1));
    draw("Value", [](Pcg& p, Args&) { return Real(p.Value(), true); }, Arity::Exactly(1));
    draw("ValueDouble", [](Pcg& p, Args&) { return Real(p.ValueDouble(), false); }, Arity::Exactly(1));
    draw("RangeF32", [](Pcg& p, Args& a) {
        bool f = false;
        const float lo = (float)FloatArg(a, 1, f), hi = (float)FloatArg(a, 2, f);
        const float span = hi - lo, v = p.Value(), scaled = v * span;
        return Real((float)(lo + scaled), true);
    }, Arity::Exactly(3));
    draw("RangeF64", [](Pcg& p, Args& a) {
        bool f = false;
        const double lo = FloatArg(a, 1, f), hi = FloatArg(a, 2, f);
        return Real(lo + p.ValueDouble() * (hi - lo), false);
    }, Arity::Exactly(3));
    draw("RangeI32", [](Pcg& p, Args& a) {
        const std::int64_t lo = IntArg(a, 1), hi = IntArg(a, 2);
        if (hi <= lo) return Int(lo);
        return Int(lo + (std::int64_t)p.Below((std::uint32_t)(U64)(hi - lo)));
    }, Arity::Exactly(3));
    draw("Below", [](Pcg& p, Args& a) { return UInt(p.Below((std::uint32_t)IntArg(a, 1))); }, Arity::Exactly(2));
    draw("Below64", [](Pcg& p, Args& a) { return ULong(p.Below64((U64)IntArg(a, 1))); }, Arity::Exactly(2));
    draw("RangeI64", [](Pcg& p, Args& a) {
        const std::int64_t lo = IntArg(a, 1), hi = IntArg(a, 2);
        if (hi <= lo) return Long(lo);
        return Long((std::int64_t)((U64)lo + p.Below64((U64)hi - (U64)lo)));
    }, Arity::Exactly(3));
    draw("Between", [](Pcg& p, Args& a) {
        const std::int64_t lo = IntArg(a, 1), hi = IntArg(a, 2);
        if (hi <= lo) return Long(lo);
        const U64 span = (U64)hi - (U64)lo;
        if (span == ~0ull) return Long((std::int64_t)p.Next64());
        return Long((std::int64_t)((U64)lo + p.Below64(span + 1)));
    }, Arity::Exactly(3));
    draw("Bool", [](Pcg& p, Args&) { return V{(p.Next32() & 1) != 0}; }, Arity::Exactly(1));
    draw("Chance", [](Pcg& p, Args& a) { bool f = false; const float q = (float)FloatArg(a, 1, f); return V{p.Value() < q}; }, Arity::Exactly(2));
    draw("Gaussian", [](Pcg& p, Args& a) {
        bool f = false;
        const float mean = a.Size() > 1 ? (float)FloatArg(a, 1, f) : 0.0f, sd = a.Size() > 2 ? (float)FloatArg(a, 2, f) : 1.0f;
        const double u1 = 1.0 - p.ValueDouble(), u2 = p.ValueDouble();
        const double r = std::sqrt(-2.0 * (double)std::log((long double)u1));
        const float z = (float)(r * (double)std::cos((long double)(6.283185307179586 * u2)));
        return Real((float)(mean + sd * z), true);
    }, Arity::Between(1, 3));
    draw("Pick", [](Pcg& p, Args& a) {
        auto xs = a.List(1);
        if (xs->empty()) throw PanicError("Pick from an empty slice", 0);
        return (*xs)[(std::size_t)p.Below64(xs->size())];
    }, Arity::Exactly(2));
    auto shuffle = [](Pcg& p, Args& a) {
        // `ShuffleList(ref xs)`: the List inside the `ref` mark (design notes 139, 229); a List is shared, so its items
        // change in place
        auto refList = detail::IsRefMark(a[1]) ? a[1].AsMap()->at("__ref").AsArray() : nullptr;
        auto xs = refList ? refList : a.List(1);
        const U64 n = xs->size();
        for (U64 i = n < 2 ? 0 : n - 1; i > 0; --i) {
            const U64 j = i < 4294967295ull ? p.Below((std::uint32_t)(i + 1)) : p.Below64(i + 1);
            std::swap((*xs)[(std::size_t)i], (*xs)[(std::size_t)j]);
        }
        if (refList) return RefReturn(a, V{}, {{0, a[1].AsMap()->at("__ref")}});   // the call's first argument (self is not one)
        return V{};
    };
    draw("Shuffle", shuffle, Arity::Exactly(2));
    draw("ShuffleList", shuffle, Arity::Exactly(2));
    draw("ShuffleI32", shuffle, Arity::Exactly(2));   // the C interface's int shuffle (design note 229)
    draw("WeightedIndex", [](Pcg& p, Args& a) {
        auto ws = a.List(1);
        double total = 0;
        for (const V& w : *ws) if (w.AsNumber() > 0.0) total += (double)(float)w.AsNumber();
        if (!(total > 0.0)) return Int(-1);
        const double r = p.ValueDouble() * total;
        double acc = 0;
        int last = -1;
        for (std::size_t i = 0; i < ws->size(); ++i) {
            const double w = (double)(float)(*ws)[i].AsNumber();
            if (!(w > 0.0)) continue;
            acc += w;
            last = (int)i;
            if (r < acc) return Int((std::int64_t)i);
        }
        return Int(last);
    }, Arity::Exactly(2));
    // GetState(out) / SetState(text) (save games): "pcg32:" and the four words as 16 hex digits each, 73 bytes,
    // written into and read from a list of bytes (natively a slice, `buf.Items()`)
    m.Method(T, "GetState", [](Args& a) {
        const Pcg p = Load(Self(a, kRng));
        auto out = a.List(1);
        static const char* hex = "0123456789abcdef";
        std::string t = "pcg32";
        for (U64 w : {p.state, p.inc, p.seed, p.stream}) {
            t += ':';
            for (int k = 60; k >= 0; k -= 4) t += hex[(w >> k) & 15];
        }
        if (out->size() < t.size()) throw PanicError("index " + std::to_string(out->size()) + " out of range for length " + std::to_string(out->size()), 0);
        for (std::size_t i = 0; i < t.size(); ++i) (*out)[i] = Typed((unsigned char)t[i], IntKind::U8);
        return ULong(t.size());
    }, Arity::Exactly(2));
    m.Method(T, "SetState", [](Args& a) {
        auto self = Self(a, kRng);
        auto in = a.List(1);
        std::string t;
        for (const V& b : *in) t += (char)(unsigned char)(detail::IntOf(b) ? *detail::IntOf(b) : 0);
        U64 v[4] = {0, 0, 0, 0};
        if (t.size() < 6 || t.compare(0, 6, "pcg32:") != 0) return V{false};
        std::size_t pos = 6;
        for (int k = 0; k < 4; ++k) {
            std::size_t end = t.size();
            if (k < 3) { end = t.find(':', pos); if (end == std::string::npos) return V{false}; }
            if (end < pos || end - pos != 16) return V{false};
            for (std::size_t i = pos; i < end; ++i) {
                const int d = detail::HexDigit(t[i]);
                if (d < 0) return V{false};
                v[k] = (v[k] << 4) | (U64)d;
            }
            pos = end + 1;
        }
        if ((v[1] & 1) == 0) return V{false};
        Pcg p;
        p.state = v[0]; p.inc = v[1]; p.seed = v[2]; p.stream = v[3];
        Store(self, p);
        return V{true};
    }, Arity::Exactly(2));
    m.Method(T, "Fork", [](Args& a) { return Fork(Load(Self(a, kRng)), (U64)IntArg(a, 1)); }, Arity::Exactly(2));
    // ForkNamed(text) and ForkNamedBytes(bytes): Fork of the name's FNV-1a (design note 229)
    auto fnv = [](const std::string& name) {
        U64 h = 14695981039346656037ull;   // dup-allow: okay.hash's FNV-1a, which ForkNamed hashes with (okayscript_lang may not use the engine's StringId)
        for (unsigned char c : name) h = (h ^ c) * 1099511628211ull;   // dup-allow: the same FNV-1a step
        return h;
    };
    m.Method(T, "ForkNamed", [fnv](Args& a) { return Fork(Load(Self(a, kRng)), fnv(a.String(1))); }, Arity::Exactly(2));
    m.Method(T, "ForkNamedBytes", [fnv](Args& a) {
        auto bytes = a[1].AsArray();
        if (!bytes) a.Fail("argument 1 must be an array of unsigned char");
        std::string name;
        for (const V& b : *bytes) name += (char)(unsigned char)(detail::IntOf(b) ? *detail::IntOf(b) : 0);
        return Fork(Load(Self(a, kRng)), fnv(name));
    }, Arity::Exactly(2));
    m.Method(T, "Equals", [](Args& a) {
        const Pcg p = Load(Self(a, kRng));
        auto o = a[1].AsMap();
        if (!o) a.Fail("argument 1 must be a Rng");
        const Pcg q = Load(o);
        return V{p.state == q.state && p.inc == q.inc};
    }, Arity::Exactly(2));
}

// ---- okay.time: DateTime and the calendar (okayscript/okay/time.okay) -----------------------------------------------
constexpr const char* kDateTime = "okay.time.DateTime";
constexpr std::int64_t kNs = 1000000000, kDay = 86400, kCycle = 146097, kMarch0 = 719468;
std::int64_t FloorDiv(std::int64_t a, std::int64_t b) { const std::int64_t q = a / b; return a % b < 0 ? q - 1 : q; }
std::int64_t FloorMod(std::int64_t a, std::int64_t b) { return a - FloorDiv(a, b) * b; }
bool Leap(std::int64_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
int DaysIn(std::int64_t y, std::int64_t mo) {
    if (mo < 1 || mo > 12) return 0;
    if (mo == 2) return Leap(y) ? 29 : 28;
    return mo == 4 || mo == 6 || mo == 9 || mo == 11 ? 30 : 31;
}
std::int64_t DaysFromCivil(std::int64_t year, std::int64_t month, std::int64_t day) {
    const std::int64_t y = month <= 2 ? year - 1 : year;
    const std::int64_t cycle = FloorDiv(y, 400), yoc = y - cycle * 400;
    const std::int64_t mm = month > 2 ? month - 3 : month + 9;
    const std::int64_t doy = (153 * mm + 2) / 5 + day - 1;
    return cycle * kCycle + yoc * 365 + yoc / 4 - yoc / 100 + doy - kMarch0;
}
struct Civil { std::int64_t year = 1970, month = 1, day = 1, hour = 0, minute = 0, second = 0, ns = 0; };
Civil FromDays(std::int64_t days) {
    const std::int64_t z = days + kMarch0, cycle = FloorDiv(z, kCycle), doc = z - cycle * kCycle;
    const std::int64_t yoc = (doc - doc / 1460 + doc / 36524 - doc / (kCycle - 1)) / 365;
    const std::int64_t doy = doc - (365 * yoc + yoc / 4 - yoc / 100), mp = (5 * doy + 2) / 153;
    Civil c;
    c.day = doy - (153 * mp + 2) / 5 + 1;
    c.month = mp < 10 ? mp + 3 : mp - 9;
    c.year = yoc + cycle * 400 + (c.month <= 2 ? 1 : 0);
    return c;
}
Civil FromUnix(std::int64_t seconds, std::int64_t nanosecond) {
    const std::int64_t s = seconds + FloorDiv(nanosecond, kNs), days = FloorDiv(s, kDay), rest = s - days * kDay;
    Civil c = FromDays(days);
    c.hour = rest / 3600; c.minute = rest / 60 % 60; c.second = rest % 60; c.ns = FloorMod(nanosecond, kNs);
    return c;
}
V MakeDateTime(const Civil& c) {
    V o = Object(kDateTime, true);
    auto& m = *o.AsMap();
    m["year"] = Long(c.year); m["month"] = Int(c.month); m["day"] = Int(c.day); m["hour"] = Int(c.hour);
    m["minute"] = Int(c.minute); m["second"] = Int(c.second); m["nanosecond"] = Int(c.ns);
    return o;
}
Civil LoadCivil(const Value::MapRef& m) {
    Civil c;
    c.year = FieldInt(m, "year"); c.month = FieldInt(m, "month"); c.day = FieldInt(m, "day"); c.hour = FieldInt(m, "hour");
    c.minute = FieldInt(m, "minute"); c.second = FieldInt(m, "second"); c.ns = FieldInt(m, "nanosecond");
    return c;
}
void Pad(std::string& o, std::int64_t v, int width) {
    const std::string d = std::to_string(v);
    for (int k = (int)d.size(); k < width; ++k) o += '0';
    o += d;
}
std::int64_t UnixSeconds(const Civil& c) { return DaysFromCivil(c.year, c.month, c.day) * kDay + c.hour * 3600 + c.minute * 60 + c.second; }
int Weekday(const Civil& c) { return (int)FloorMod(DaysFromCivil(c.year, c.month, c.day) + 3, 7) + 1; }

// okay.time's ParseIso (time.okay has the rules): ISO 8601 date, or date and time with seconds, an optional fraction
// (9 digits kept), and `Z` or an offset; the result in UTC.
bool ParseIso(const std::string& s, Civil& out) {
    std::size_t i = 0;
    auto digits = [&](int n) -> std::int64_t {
        std::int64_t v = 0;
        for (int k = 0; k < n; ++k, ++i) {
            if (i >= s.size() || s[i] < '0' || s[i] > '9') return -1;
            v = v * 10 + (s[i] - '0');
        }
        return v;
    };
    auto take = [&](char c) { if (i < s.size() && s[i] == c) { ++i; return true; } return false; };
    std::int64_t year = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
        const std::int64_t sign = s[i] == '-' ? -1 : 1;
        const std::size_t from = ++i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9' && i - from < 12) year = year * 10 + (s[i++] - '0');
        if (i - from < 4) return false;
        year *= sign;
    } else if ((year = digits(4)) < 0) {
        return false;
    }
    if (!take('-')) return false;
    const std::int64_t month = digits(2);
    if (month < 1 || month > 12 || !take('-')) return false;
    const std::int64_t day = digits(2);
    if (day < 1 || day > DaysIn(year, month)) return false;
    Civil t;
    t.year = year; t.month = month; t.day = day;
    if (i == s.size()) { out = t; return true; }
    if (!(take('T') || take('t') || take(' '))) return false;
    const std::int64_t hour = digits(2);
    if (hour < 0 || hour > 23 || !take(':')) return false;
    const std::int64_t minute = digits(2);
    if (minute < 0 || minute > 59 || !take(':')) return false;
    const std::int64_t second = digits(2);
    if (second < 0 || second > 59) return false;
    std::int64_t nano = 0;
    if (take('.')) {
        const std::size_t from = i;
        std::int64_t scale = kNs;
        for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; ++i)
            if (scale > 1) { scale /= 10; nano += (s[i] - '0') * scale; }
        if (i == from) return false;
    }
    std::int64_t offset = 0;
    if (!(take('Z') || take('z'))) {
        if (i >= s.size() || (s[i] != '+' && s[i] != '-')) return false;
        const std::int64_t east = s[i++] == '+' ? 1 : -1;
        const std::int64_t oh = digits(2);
        if (oh < 0 || oh > 23 || !take(':')) return false;
        const std::int64_t om = digits(2);
        if (om < 0 || om > 59) return false;
        offset = east * (oh * 3600 + om * 60);
    }
    if (i != s.size()) return false;
    t.hour = hour; t.minute = minute; t.second = second;
    out = FromUnix(UnixSeconds(t) - offset, nano);
    return true;
}

void InstallTime(Interpreter& in) {
    ModuleBuilder m{in, "time"};
    m.Const("NS_PER_SECOND", V::Int(kNs, IntKind::I64));
    m.Const("SECONDS_PER_DAY", V::Int(kDay, IntKind::I64));
    m.Fn("IsLeapYear", [](Args& a) { return V{Leap(IntArg(a, 0))}; }, Arity::Exactly(1));
    m.Fn("DaysInMonth", [](Args& a) { return Int(DaysIn(IntArg(a, 0), IntArg(a, 1))); }, Arity::Exactly(2));
    m.Fn("DaysFromCivil", [](Args& a) { return Long(DaysFromCivil(IntArg(a, 0), IntArg(a, 1), IntArg(a, 2))); }, Arity::Exactly(3));
    m.Fn("FromDays", [](Args& a) { return MakeDateTime(FromDays(IntArg(a, 0))); }, Arity::Exactly(1));
    m.Fn("FromUnix", [](Args& a) { return MakeDateTime(FromUnix(IntArg(a, 0), IntOr(a, 1, 0))); }, Arity::Between(1, 2));
    m.Fn("FromUnixNs", [](Args& a) {
        const std::int64_t ns = IntArg(a, 0), s = FloorDiv(ns, kNs);
        return MakeDateTime(FromUnix(s, ns - s * kNs));
    }, Arity::Exactly(1));
    m.Fn("DateTime", [](Args&) { return MakeDateTime(Civil{}); }, Arity::Exactly(0));
    m.Fn("ParseIso", [](Args& a) {
        V out = RefIn(a, 1);
        Civil c;
        const bool ok = ParseIso(a.String(0), c);
        return RefReturn(a, V{ok}, {{1, ok ? MakeDateTime(c) : out}});
    }, Arity::Exactly(2));
    const std::string T = kDateTime;
    m.Method(T, "UnixSeconds", [](Args& a) { return Long(UnixSeconds(LoadCivil(Self(a, kDateTime)))); }, Arity::Exactly(1));
    m.Method(T, "UnixNs", [](Args& a) { const Civil c = LoadCivil(Self(a, kDateTime)); return Long(UnixSeconds(c) * kNs + c.ns); }, Arity::Exactly(1));
    m.Method(T, "Weekday", [](Args& a) { return Int(Weekday(LoadCivil(Self(a, kDateTime)))); }, Arity::Exactly(1));
    m.Method(T, "DayOfYear", [](Args& a) {
        const Civil c = LoadCivil(Self(a, kDateTime));
        return Int(DaysFromCivil(c.year, c.month, c.day) - DaysFromCivil(c.year, 1, 1) + 1);
    }, Arity::Exactly(1));
    m.Method(T, "Valid", [](Args& a) {
        const Civil c = LoadCivil(Self(a, kDateTime));
        return V{c.month >= 1 && c.month <= 12 && c.day >= 1 && c.day <= DaysIn(c.year, c.month) && c.hour >= 0 &&
                 c.hour <= 23 && c.minute >= 0 && c.minute <= 59 && c.second >= 0 && c.second <= 59 && c.ns >= 0 && c.ns < kNs};
    }, Arity::Exactly(1));
    m.Method(T, "Iso", [](Args& a) {
        const Civil c = LoadCivil(Self(a, kDateTime));
        std::string o;
        if (c.year < 0 || c.year > 9999) o += c.year < 0 ? "-" : "+";
        Pad(o, c.year < 0 ? -c.year : c.year, 4);
        o += '-'; Pad(o, c.month, 2); o += '-'; Pad(o, c.day, 2); o += 'T';
        Pad(o, c.hour, 2); o += ':'; Pad(o, c.minute, 2); o += ':'; Pad(o, c.second, 2);
        if (c.ns != 0) {
            std::int64_t frac = c.ns;
            int width = 9;
            while (frac % 1000 == 0) { frac /= 1000; width -= 3; }
            o += '.';
            Pad(o, frac, width);
        }
        return V{o + "Z"};
    }, Arity::Exactly(1));
    m.Method(T, "Format", [](Args& a) {   // okay.time's patterns (design note 184)
        static const char* days[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
        static const char* months[] = {"January", "February", "March", "April", "May", "June", "July", "August",
                                       "September", "October", "November", "December"};
        const Civil c = LoadCivil(Self(a, kDateTime));
        const std::string p = a.String(1);
        std::string o;
        for (std::size_t i = 0; i < p.size();) {
            if (p[i] != '%' || i + 1 >= p.size()) { o += p[i++]; continue; }
            const char f = p[i + 1];
            i += 2;
            switch (f) {
                case 'Y': if (c.year < 0) o += '-'; Pad(o, c.year < 0 ? -c.year : c.year, 4); break;
                case 'm': Pad(o, c.month, 2); break;
                case 'd': Pad(o, c.day, 2); break;
                case 'H': Pad(o, c.hour, 2); break;
                case 'I': Pad(o, c.hour % 12 == 0 ? 12 : c.hour % 12, 2); break;
                case 'p': o += c.hour < 12 ? "AM" : "PM"; break;
                case 'M': Pad(o, c.minute, 2); break;
                case 'S': Pad(o, c.second, 2); break;
                case 'L': Pad(o, c.ns / 1000000, 3); break;
                case 'j': Pad(o, DaysFromCivil(c.year, c.month, c.day) - DaysFromCivil(c.year, 1, 1) + 1, 3); break;
                case 'a': case 'A': {
                    const std::string name = days[Weekday(c) - 1];
                    o += f == 'a' ? name.substr(0, 3) : name;
                    break;
                }
                case 'b': case 'B': {
                    const std::string name = months[c.month >= 1 && c.month <= 11 ? c.month - 1 : 11];
                    o += f == 'b' ? name.substr(0, 3) : name;
                    break;
                }
                case '%': o += '%'; break;
                default: o += '%'; o += f; break;
            }
        }
        return V{o};
    }, Arity::Exactly(2));
    m.Method(T, "HttpDate", [](Args& a) {
        static const char* days[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
        static const char* months[] = {" Jan ", " Feb ", " Mar ", " Apr ", " May ", " Jun ", " Jul ", " Aug ", " Sep ", " Oct ", " Nov ", " Dec "};
        const Civil c = LoadCivil(Self(a, kDateTime));
        std::string o = days[Weekday(c) - 1];
        o += ", ";
        Pad(o, c.day, 2);
        o += months[c.month >= 1 && c.month <= 11 ? c.month - 1 : 11];
        Pad(o, c.year, 4);
        o += ' '; Pad(o, c.hour, 2); o += ':'; Pad(o, c.minute, 2); o += ':'; Pad(o, c.second, 2);
        return V{o + " GMT"};
    }, Arity::Exactly(1));
}

// ---- okay.json: Write (the JSON text of a value, with no spaces) -------------------------------------------------------
void JsonWrite(std::string& out, const V& v, int depth) {
    if (depth > 512) throw RuntimeError("json.Write: deeper than 512 levels", 0);
    if (v.IsBool()) { out += v.AsBool() ? "true" : "false"; return; }
    if (const okayscript::Real* r = v.RealPtr()) { out += std::isfinite(r->v) ? v.AsString() : "null"; return; }
    if (v.IsNumber()) { out += v.AsString(); return; }
    if (v.IsString()) { detail::JsonEscape(v.AsString(), out); return; }
    if (auto xs = v.AsArray()) {
        out += '[';
        for (std::size_t i = 0; i < xs->size(); ++i) { if (i) out += ','; JsonWrite(out, (*xs)[i], depth + 1); }
        out += ']';
        return;
    }
    if (auto m = v.AsMap()) {
        if (m->count("__lib") || m->count("__class") || m->count("__fn") || m->count("__lambda"))
            throw RuntimeError("json.Write: JSON has no form for this value (it takes bool, numbers, text, lists and maps)", 0);
        out += '{';
        bool first = true;
        for (auto& kv : *m) {
            if (!first) out += ',';
            first = false;
            detail::JsonEscape(kv.first, out);
            out += ':';
            JsonWrite(out, kv.second, depth + 1);
        }
        out += '}';
        return;
    }
    throw RuntimeError("json.Write: JSON has no form for this value (it takes bool, numbers, text, lists and maps)", 0);
}

void InstallJson(Interpreter& in) {
    ModuleBuilder m{in, "json"};
    m.Const("kMaxDepth", V::Int(512, IntKind::I64));
    m.Fn("Write", [](Args& a) { std::string out; JsonWrite(out, a[0], 0); return V{out}; }, Arity::Exactly(1));
}

// ---- okay.log: Logger (okayscript/okay/log.okay) -----------------------------------------------------------------------
constexpr const char* kLogger = "okay.log.Logger";
const char* LevelName(std::int64_t l) { return l == 0 ? "DEBUG" : l == 1 ? "INFO" : l == 2 ? "WARNING" : l == 3 ? "ERROR" : ""; }
// "2026-12-10T16:05:09.042Z": the UTC time to the millisecond (log.AppendTime).
std::string TimeText(std::int64_t ns) {
    std::int64_t second = ns / kNs, rest = ns - second * kNs;
    if (rest < 0) { rest += kNs; --second; }
    const Civil c = FromUnix(second, 0);
    std::string o;
    if (c.year < 0 || c.year > 9999) o += c.year < 0 ? "-" : "+";
    Pad(o, c.year < 0 ? -c.year : c.year, 4);
    o += '-'; Pad(o, c.month, 2); o += '-'; Pad(o, c.day, 2); o += 'T';
    Pad(o, c.hour, 2); o += ':'; Pad(o, c.minute, 2); o += ':'; Pad(o, c.second, 2);
    o += '.'; Pad(o, rest / 1000000, 3);
    return o + "Z";
}
std::string LoggerLine(const Value::MapRef& self, std::int64_t level, const std::string& message) {
    std::string out;
    if (FieldInt(self, "times")) {
        const std::int64_t ns = (std::int64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        out = TimeText(ns) + " ";
    }
    return out + LevelName(level) + " " + message + "\n";
}

void InstallLogModule(Interpreter& in) {
    ModuleBuilder m{in, "log"};
    V level = V::MakeMap();
    (*level.AsMap())["Debug"] = V::Int(0, IntKind::I32); (*level.AsMap())["Info"] = V::Int(1, IntKind::I32);
    (*level.AsMap())["Warning"] = V::Int(2, IntKind::I32); (*level.AsMap())["Error"] = V::Int(3, IntKind::I32);
    m.Const("Level", level);
    m.Fn("LevelName", [](Args& a) { return V{std::string(LevelName(IntArg(a, 0)))}; }, Arity::Exactly(1));
    m.Fn("Logger", [](Args& a) {
        V o = Object(kLogger);
        (*o.AsMap())["minimum"] = Int(IntOr(a, 0, 1));
        (*o.AsMap())["times"] = Int(0);
        (*o.AsMap())["fd"] = Long(2);
        return o;
    }, Arity::Between(0, 1));
    m.Fn("TimeText", [](Args& a) { return V{TimeText(IntArg(a, 0))}; }, Arity::Exactly(1));
    const std::string T = kLogger;
    m.Method(T, "SetLevel", [](Args& a) { (*Self(a, kLogger))["minimum"] = Int(IntArg(a, 1)); return V{}; }, Arity::Exactly(2));
    m.Method(T, "WithTimes", [](Args& a) { (*Self(a, kLogger))["times"] = Int(a.Size() > 1 && !a.Bool(1) ? 0 : 1); return V{}; }, Arity::Between(1, 2));
    m.Method(T, "ToStdout", [](Args& a) { (*Self(a, kLogger))["fd"] = Long(a.Size() > 1 && !a.Bool(1) ? 2 : 1); return V{}; }, Arity::Between(1, 2));
    m.Method(T, "Enabled", [](Args& a) { return V{IntArg(a, 1) >= FieldInt(Self(a, kLogger), "minimum")}; }, Arity::Exactly(2));
    m.Method(T, "Line", [](Args& a) { return V{LoggerLine(Self(a, kLogger), IntArg(a, 1), a.String(2))}; }, Arity::Exactly(3));
    Interpreter* self = &in;
    auto write = [self](Args& a, std::int64_t level, const std::string& message) {
        auto me = Self(a, kLogger);
        if (level < FieldInt(me, "minimum")) return V{};
        const std::string line = LoggerLine(me, level, message);
        auto file = me->find("path");
        if (file != me->end() && !file->second.AsString().empty()) {   // ToFile (StdlibSystem.cpp, the command line's)
            auto writer = self->Rt().natives.find("okay.log.Logger.__WriteFile");
            if (writer != self->Rt().natives.end()) {
                std::vector<V> args{a[0], V{line}};
                Args fa(self->Rt(), writer->first, args, a.Line());
                writer->second.fn(fa);
                return V{};
            }
        }
        std::ostream& o = self->Output();
        if (FieldInt(me, "fd") == 1) { o << line; o.flush(); }
        else { o.flush(); std::cerr << line; std::cerr.flush(); }
        return V{};
    };
    m.Method(T, "Log", [write](Args& a) { return write(a, IntArg(a, 1), a.String(2)); }, Arity::Exactly(3));
    static const char* names[] = {"Debug", "Info", "Warning", "Error"};
    for (int l = 0; l < 4; ++l)
        m.Method(T, names[l], [write, l](Args& a) { return write(a, l, a.String(1)); }, Arity::Exactly(2));
}

// ---- the prelude's Set<T> (okay.collections): `Set<int>()` -------------------------------------------------------------
constexpr const char* kSet = "okay.collections.Set";
using Items = std::shared_ptr<ValueList>;
Items SetValues(Args& a, std::size_t i) {
    auto m = i < a.Size() ? a[i].AsMap() : nullptr;
    if (!m || !m->count("__lib") || (*m)["__lib"].AsString() != kSet) a.Fail("argument " + std::to_string(i + 1) + " must be a Set");
    return (*m)["items"].AsArray();
}
bool SetIndexOf(const ValueList& xs, const V& x, std::size_t& at) {
    for (at = 0; at < xs.size(); ++at) if (ValuesEqual(xs[at], x)) return true;
    return false;
}
V NewSet() {
    V o = Object(kSet);
    (*o.AsMap())["items"] = V::MakeArray();
    return o;
}

// List methods the VM's list table lacks: xs.Items(), the items as a slice (the VM's list itself: a change to the
// slice's items is a change to the list's, as natively).
void InstallListMethods(Interpreter& in) {
    in.Define("okay.collections.List.Items", [](Args& a) { a.List(0); return a[0]; }, Arity::Exactly(1));
    // xs.Join(separator): the items as text with the separator between them (as `print` writes each)
    in.Define("okay.collections.List.Join", [](Args& a) {
        auto xs = a.List(0);
        const std::string sep = a.Size() > 1 ? a.String(1) : std::string();
        std::string out;
        for (std::size_t i = 0; i < xs->size(); ++i) { if (i) out += sep; out += a.Rt().Text((*xs)[i]); }
        detail::CheckTextLength(out.size());
        return V{out};
    }, Arity::Between(1, 2));
}
// ---- okay.collections' Deque, PriorityQueue and PriorityQueueBy, PartialSort and binary search (design note 184).
// The heaps take the native code's steps exactly (HeapUp, HeapDown, PartialSortItems), so equal items come out in the
// same order on both sides.
bool NaturalLess(const V& x, const V& y) {   // `<` of numbers, chars, enum cases and text
    if (x.IsString() && y.IsString()) return x.AsString() < y.AsString();
    const Int64* xi = x.IntValuePtr();
    const Int64* yi = y.IntValuePtr();
    if (xi && yi) {
        if (IsUnsigned(xi->kind) && IsUnsigned(yi->kind)) return (U64)xi->v < (U64)yi->v;
        return xi->v < yi->v;
    }
    return x.AsNumber() < y.AsNumber();
}
// "before(a, b)": `<`, or the function value the caller gave
struct Before {
    Args& a;
    const V* fn;
    bool operator()(const V& x, const V& y) const {
        if (!fn) return NaturalLess(x, y);
        return a.Call(*fn, {x, y}).AsBool();
    }
};
void SiftDown(ValueList& xs, std::size_t at, std::size_t n, const Before& before) {
    std::size_t root = at;
    while (root * 2 + 1 < n) {
        std::size_t child = root * 2 + 1;
        if (child + 1 < n && before(xs[child], xs[child + 1])) ++child;
        if (!before(xs[root], xs[child])) return;
        std::swap(xs[root], xs[child]);
        root = child;
    }
}
void PartialSort(ValueList& xs, std::size_t k, const Before& before) {
    const std::size_t n = xs.size();
    if (k >= n) { detail::IntroSort(xs, before); return; }   // as natively: SortItems (design note 226)
    if (k == 0) return;
    for (std::size_t start = k / 2; start > 0;) SiftDown(xs, --start, k, before);
    for (std::size_t i = k; i < n; ++i)
        if (before(xs[i], xs[0])) { std::swap(xs[0], xs[i]); SiftDown(xs, 0, k, before); }
    for (std::size_t end = k; end > 1;) { --end; std::swap(xs[0], xs[end]); SiftDown(xs, 0, end, before); }
}
void HeapUp(ValueList& xs, std::size_t i, const Before& before) {
    while (i > 0) {
        const std::size_t parent = (i - 1) / 2;
        if (!before(xs[i], xs[parent])) return;
        std::swap(xs[i], xs[parent]);
        i = parent;
    }
}
void HeapDown(ValueList& xs, std::size_t n, const Before& before) {
    for (std::size_t i = 0;;) {
        std::size_t child = i * 2 + 1;
        if (child >= n) return;
        if (child + 1 < n && before(xs[child + 1], xs[child])) ++child;
        if (!before(xs[child], xs[i])) return;
        std::swap(xs[i], xs[child]);
        i = child;
    }
}
constexpr const char* kDeque = "okay.collections.Deque";
constexpr const char* kQueue = "okay.collections.PriorityQueue";
constexpr const char* kQueueBy = "okay.collections.PriorityQueueBy";
ValueList& ItemsOf(const Value::MapRef& m) { return *(*m)["items"].AsArray(); }
V Kept(const V& x) { V v = x; detail::Settle(v); return v; }
Value::MapRef QueueSelf(Args& a) {
    auto m = a.Size() ? a[0].AsMap() : nullptr;
    if (m && m->count("__lib") && ((*m)["__lib"].AsString() == kQueue || (*m)["__lib"].AsString() == kQueueBy)) return m;
    a.Fail("needs a PriorityQueue");
}

void InstallMoreCollections(Interpreter& in) {
    auto def = [&in](const std::string& name, NativeFn fn, Arity arity) { in.Define(name, std::move(fn), arity); };
    def("okay.collections.List.PartialSort", [](Args& a) {
        PartialSort(*a.List(0), (std::size_t)IntArg(a, 1), Before{a, nullptr});
        return V{};
    }, Arity::Exactly(2));
    // SortBy (introsort, as natively), StableSort and StableSortBy (equal items keep their order, so any stable sort
    // gives the native merge sort's result; design note 226)
    def("okay.collections.List.SortBy", [](Args& a) {
        const V fn = a[1];
        detail::IntroSort(*a.List(0), Before{a, &fn});
        return V{};
    }, Arity::Exactly(2));
    def("okay.collections.List.StableSort", [](Args& a) {
        auto& xs = *a.List(0);
        const Before before{a, nullptr};
        std::stable_sort(xs.begin(), xs.end(), [&](const V& x, const V& y) { return before(x, y); });
        return V{};
    }, Arity::Exactly(1));
    def("okay.collections.List.StableSortBy", [](Args& a) {
        const V fn = a[1];
        auto& xs = *a.List(0);
        const Before before{a, &fn};
        std::stable_sort(xs.begin(), xs.end(), [&](const V& x, const V& y) { return before(x, y); });
        return V{};
    }, Arity::Exactly(2));
    def("okay.collections.List.PartialSortBy", [](Args& a) {
        const V fn = a[2];
        PartialSort(*a.List(0), (std::size_t)IntArg(a, 1), Before{a, &fn});
        return V{};
    }, Arity::Exactly(3));
    // Deque<T>(): a list underneath, the same results and panics as the native ring buffer
    def(kDeque, [](Args&) { V o = Object(kDeque); (*o.AsMap())["items"] = V::MakeArray(); return o; }, Arity::Exactly(0));
    const std::string D = kDeque;
    auto items = [](Args& a) -> ValueList& { return ItemsOf(Self(a, kDeque)); };
    def(D + ".Length", [items](Args& a) { return ULong(items(a).size()); }, Arity::Exactly(1));
    def(D + ".IsEmpty", [items](Args& a) { return V{items(a).empty()}; }, Arity::Exactly(1));
    def(D + ".PushBack", [items](Args& a) { items(a).push_back(Kept(a[1])); return V{}; }, Arity::Exactly(2));
    def(D + ".PushFront", [items](Args& a) { auto& xs = items(a); xs.insert(xs.begin(), Kept(a[1])); return V{}; }, Arity::Exactly(2));
    def(D + ".PopFront", [items](Args& a) {
        auto& xs = items(a);
        if (xs.empty()) throw PanicError("PopFront on an empty Deque", 0);
        V x = xs.front();
        xs.erase(xs.begin());
        return x;
    }, Arity::Exactly(1));
    def(D + ".PopBack", [items](Args& a) {
        auto& xs = items(a);
        if (xs.empty()) throw PanicError("PopBack on an empty Deque", 0);
        V x = xs.back();
        xs.pop_back();
        return x;
    }, Arity::Exactly(1));
    auto at = [items](Args& a) {
        auto& xs = items(a);
        const std::int64_t i = IntArg(a, 1);
        if (i < 0 || (U64)i >= xs.size()) detail::IndexPanic(a[1], xs.size());
        return xs[(std::size_t)i];
    };
    def(D + ".At", at, Arity::Exactly(2));
    def(D + ".Get", at, Arity::Exactly(2));
    def(D + ".Front", [items](Args& a) {
        auto& xs = items(a);
        if (xs.empty()) throw PanicError("Front of an empty Deque", 0);
        return xs.front();
    }, Arity::Exactly(1));
    def(D + ".Back", [items](Args& a) {
        auto& xs = items(a);
        if (xs.empty()) throw PanicError("Back of an empty Deque", 0);
        return xs.back();
    }, Arity::Exactly(1));
    def(D + ".Clear", [items](Args& a) { items(a).clear(); return V{}; }, Arity::Exactly(1));
    // PriorityQueue<T>() (smallest first by `<`) and PriorityQueueBy<T>(before)
    def(kQueue, [](Args&) { V o = Object(kQueue); (*o.AsMap())["items"] = V::MakeArray(); return o; }, Arity::Exactly(0));
    def(kQueueBy, [](Args& a) {
        V o = Object(kQueueBy);
        (*o.AsMap())["items"] = V::MakeArray();
        (*o.AsMap())["before"] = a[0];
        return o;
    }, Arity::Exactly(1));
    auto order = [](Args& a, const Value::MapRef& q, V& fn) {
        auto it = q->find("before");
        if (it == q->end()) return Before{a, nullptr};
        fn = it->second;
        return Before{a, &fn};
    };
    for (const std::string T : {std::string(kQueue), std::string(kQueueBy)}) {
        def(T + ".Length", [](Args& a) { return ULong(ItemsOf(QueueSelf(a)).size()); }, Arity::Exactly(1));
        def(T + ".Push", [order](Args& a) {
            auto q = QueueSelf(a);
            V fn;
            const Before b = order(a, q, fn);
            auto& xs = ItemsOf(q);
            xs.push_back(Kept(a[1]));
            HeapUp(xs, xs.size() - 1, b);
            return V{};
        }, Arity::Exactly(2));
        def(T + ".Pop", [order](Args& a) {
            auto q = QueueSelf(a);
            auto& xs = ItemsOf(q);
            if (xs.empty()) throw PanicError("Pop on an empty PriorityQueue", 0);
            V fn;
            const Before b = order(a, q, fn);
            std::swap(xs.front(), xs.back());
            V first = xs.back();
            xs.pop_back();
            HeapDown(xs, xs.size(), b);
            return first;
        }, Arity::Exactly(1));
        def(T + ".Peek", [](Args& a) {
            auto& xs = ItemsOf(QueueSelf(a));
            if (xs.empty()) throw PanicError("Peek on an empty PriorityQueue", 0);
            return xs.front();
        }, Arity::Exactly(1));
        def(T + ".Clear", [](Args& a) { ItemsOf(QueueSelf(a)).clear(); return V{}; }, Arity::Exactly(1));
    }
    // LowerBound, UpperBound and BinarySearch on a sorted list (natively a slice: `xs.Items()`); builtins, so a
    // program's own function of the name wins (design note 140)
    auto& b = in.Rt().builtins;
    auto bound = [](std::vector<V>& a, bool upper) -> std::size_t {
        auto xs = a.size() >= 2 ? a[0].AsArray() : nullptr;
        if (!xs) throw RuntimeError("needs a sorted list and a value", 0);
        std::size_t lo = 0, hi = xs->size();
        while (lo < hi) {
            const std::size_t mid = lo + (hi - lo) / 2;
            if (upper ? !NaturalLess(a[1], (*xs)[mid]) : NaturalLess((*xs)[mid], a[1])) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    };
    b["LowerBound"] = [bound](std::vector<V>& a) { return ULong(bound(a, false)); };
    b["UpperBound"] = [bound](std::vector<V>& a) { return ULong(bound(a, true)); };
    b["BinarySearch"] = [bound](std::vector<V>& a) {
        const std::size_t at = bound(a, false);
        auto xs = a[0].AsArray();
        return Long(at < xs->size() && !NaturalLess(a[1], (*xs)[at]) ? (std::int64_t)at : -1);
    };
}

// The prelude's `string(s)`: a string holding a copy of the text (`string()` is the empty text).
void InstallStringConstructor(Interpreter& in) {
    in.Define("string", [](Args& a) { return V{a.Size() ? a.String(0) : std::string()}; }, Arity::Between(0, 1));
}

void InstallSet(Interpreter& in) {
    in.Define(kSet, [](Args&) { return NewSet(); }, Arity::Exactly(0));
    const std::string T = kSet;
    auto def = [&in, T](const char* name, NativeFn fn, Arity arity) { in.Define(T + "." + name, std::move(fn), arity); };
    def("Length", [](Args& a) { return ULong(SetValues(a, 0)->size()); }, Arity::Exactly(1));
    def("IsEmpty", [](Args& a) { return V{SetValues(a, 0)->empty()}; }, Arity::Exactly(1));
    def("Add", [](Args& a) {
        auto xs = SetValues(a, 0);
        std::size_t at;
        if (SetIndexOf(*xs, a[1], at)) return V{false};
        V x = a[1];
        detail::Settle(x);
        xs->push_back(x);
        return V{true};
    }, Arity::Exactly(2));
    def("Has", [](Args& a) { std::size_t at; return V{SetIndexOf(*SetValues(a, 0), a[1], at)}; }, Arity::Exactly(2));
    def("Remove", [](Args& a) {
        auto xs = SetValues(a, 0);
        std::size_t at;
        if (!SetIndexOf(*xs, a[1], at)) return V{false};
        xs->erase(xs->begin() + (std::ptrdiff_t)at);
        return V{true};
    }, Arity::Exactly(2));
    def("Clear", [](Args& a) { SetValues(a, 0)->clear(); return V{}; }, Arity::Exactly(1));
    def("Copy", [](Args& a) { V o = NewSet(); *(*o.AsMap())["items"].AsArray() = *SetValues(a, 0); return o; }, Arity::Exactly(1));
    // 0 union, 1 intersection, 2 difference, 3 symmetric difference: a new set; both unchanged
    auto algebra = [](int op) {
        return [op](Args& a) {
            auto xs = SetValues(a, 0), ys = SetValues(a, 1);
            V o = NewSet();
            auto& out = *(*o.AsMap())["items"].AsArray();
            std::size_t at;
            for (const V& x : *xs) if ((op == 0 || op == 1) == SetIndexOf(*ys, x, at) || op == 0) out.push_back(x);
            if (op == 0 || op == 3) for (const V& y : *ys) if (!SetIndexOf(*xs, y, at)) out.push_back(y);
            return o;
        };
    };
    def("Union", algebra(0), Arity::Exactly(2));
    def("Intersection", algebra(1), Arity::Exactly(2));
    def("Difference", algebra(2), Arity::Exactly(2));
    def("SymmetricDifference", algebra(3), Arity::Exactly(2));
    def("IsSubsetOf", [](Args& a) {
        auto xs = SetValues(a, 0), ys = SetValues(a, 1);
        std::size_t at;
        for (const V& x : *xs) if (!SetIndexOf(*ys, x, at)) return V{false};
        return V{true};
    }, Arity::Exactly(2));
    def("IsDisjoint", [](Args& a) {
        auto xs = SetValues(a, 0), ys = SetValues(a, 1);
        std::size_t at;
        for (const V& x : *xs) if (SetIndexOf(*ys, x, at)) return V{false};
        return V{true};
    }, Arity::Exactly(2));
    def("Equals", [](Args& a) {
        auto xs = SetValues(a, 0), ys = SetValues(a, 1);
        std::size_t at;
        if (xs->size() != ys->size()) return V{false};
        for (const V& x : *xs) if (!SetIndexOf(*ys, x, at)) return V{false};
        return V{true};
    }, Arity::Exactly(2));
}

} // namespace
// ---- okay.base64 (design note 228): the whole-text functions and the alphabet; the slice functions (Encode,
// DecodeLenient, DecodePadded, DecodeUnpadded into a caller's byte array) are programs only.
void InstallBase64(Interpreter& in) {
    ModuleBuilder m{in, "base64"};
    m.Const("STANDARD", Int(0));
    m.Const("URL", Int(1));
    m.Fn("Value", [](Args& a) { return Int(detail::Base64Value((unsigned char)IntArg(a, 0), IntArg(a, 1) == 1)); }, Arity::Exactly(2));
    m.Fn("Chars", [](Args& a) { return V{std::string(detail::Base64Chars(IntArg(a, 0) == 1))}; }, Arity::Exactly(1));
    m.Fn("EncodedLength", [](Args& a) {
        const U64 n = (U64)IntArg(a, 0);
        return ULong(a.Bool(1) ? (n + 2) / 3 * 4 : n / 3 * 4 + (n % 3 * 4 + 2) / 3);
    }, Arity::Exactly(2));
    m.Fn("DecodedLimit", [](Args& a) { return ULong((U64)IntArg(a, 0) / 4 * 3 + 3); }, Arity::Exactly(1));
    m.Fn("EncodeText", [](Args& a) {
        return V{detail::Base64Encode(a.String(0), IntOr(a, 1, 0) == 1, a.Size() > 2 ? a.Bool(2) : true)};
    }, Arity::Between(1, 3));
    m.Fn("DecodeText", [](Args& a) {
        V out = RefIn(a, 1);
        std::string got;
        const bool ok = detail::Base64DecodeStrict(a.String(0), got, IntOr(a, 2, 0) == 1, a.Size() > 3 ? a.Bool(3) : true);
        return RefReturn(a, V{ok}, {{1, ok ? V{got} : out}});
    }, Arity::Between(2, 4));
}

// okay.async's tasks in scripts (design note 233): Delay(ms), a task that ends that many milliseconds from now, and
// Offload(), one that ends at once (the script VM has one thread: there is no blocking pool to move to). `await`,
// Wait() and Done() are the VM's own (design note 73).
void InstallAsync(Interpreter& in) {
    ModuleBuilder m{in, "async"};
    m.Fn("Delay", [](Args& a) {
        std::vector<V> ms{a[0]};
        return a.Rt().Delay(ms, a.Line());
    }, Arity::Exactly(1));
    m.Fn("Offload", [](Args& a) {
        std::vector<V> ms{Int(0)};
        return a.Rt().Delay(ms, a.Line());
    }, Arity::Exactly(0));
}

// okay.sync in scripts (design note 239): Order, Fence and Atomic<T> with okay.sync's answers. A script has one thread,
// so an Atomic is a plain value read and changed in place; the orders are checked as natively (a load cannot release,
// a store cannot acquire) and otherwise change nothing. Add and Sub wrap in T's width, as the hardware's add does;
// And, Or and Xor act on the bits; each gives the value from before. Mutex, Channel and the waiting kinds need threads,
// which scripts do not have.
constexpr const char* kAtomic = "okay.sync.Atomic";
const std::vector<std::string> kOrders = {"Relaxed", "Acquire", "Release", "AcqRel", "SeqCst"};
std::string OrderName(Args& a, std::size_t i) {   // a case of Order (its number, when it was made with the model off)
    auto m = i < a.Size() ? a[i].AsMap() : nullptr;
    if (m && m->count("__enum") && (*m)["__enum"].AsString() == "Order") return (*m)["name"].AsString();
    if (!m && i < a.Size() && a[i].IsNumber()) {
        const double n = a[i].AsNumber();
        if (n >= 0 && n < (double)kOrders.size() && n == std::floor(n)) return kOrders[(std::size_t)n];
    }
    a.Fail("argument " + std::to_string(i + 1) + " must be a sync.Order");
}
unsigned char KindOfInt(IntKind k) {   // the declaration kind of a whole-number type
    switch (k) {
        case IntKind::I8: return KI8; case IntKind::I16: return KI16; case IntKind::I64: return KI64;
        case IntKind::U8: return KU8; case IntKind::U16: return KU16; case IntKind::U32: return KU32;
        case IntKind::U64: return KU64; case IntKind::Char: return KChar; default: return KI32;
    }
}
// v as the Atomic's type: a whole number converted to it (as natively a literal takes T), anything else as it is.
V AtomicValue(Args& a, const Value::MapRef& self, std::size_t i) {
    const V& held = (*self)["value"];
    const Int64* h = held.IntValuePtr();
    if (!h) return a[i];
    if (!detail::IntOf(a[i])) a.Fail("argument " + std::to_string(i + 1) + " must be a whole number, as the Atomic holds");
    V out;
    if (!detail::TypedCoerce(KindOfInt(h->kind), a[i], out)) a.Fail("the value does not fit the Atomic's type");
    return out;
}
V AtomicBits(Args& a, char op) {
    auto self = Self(a, kAtomic);
    OrderName(a, 2);
    V& held = (*self)["value"];
    const Int64* h = held.IntValuePtr();
    if (!h) a.Fail("this operation needs an Atomic of a whole number");
    const V old = held;
    const V v = AtomicValue(a, self, 1);
    const std::int64_t x = h->v, y = *detail::IntOf(v);
    std::int64_t r = 0;
    if (op == '+') r = (std::int64_t)((U64)x + (U64)y);
    else if (op == '-') r = (std::int64_t)((U64)x - (U64)y);
    else if (op == '&') r = x & y;
    else if (op == '|') r = x | y;
    else r = x ^ y;
    held = detail::MakeTypedInt(detail::WrapTo(h->kind == IntKind::U64 ? (detail::Wide)(U64)r : (detail::Wide)r, h->kind), h->kind);
    return old;
}
void InstallSync(Interpreter& in) {
    ModuleBuilder m{in, "sync"};
    m.Const("Order", EnumConst("Order", kOrders));
    m.Fn("Fence", [](Args& a) { OrderName(a, 0); return V{}; }, Arity::Exactly(1));
    m.Fn("Atomic", [](Args& a) {   // `sync.Atomic<long>(0)`: the type written comes first
        V o = Object(kAtomic);
        const bool typed2 = a.Size() > 1 && a[0].IsString();
        V start = typed2 ? a[1] : a[0];
        const unsigned char k = typed2 ? (unsigned char)(TypeKind(a[0].AsString()) & 0x0F) : (unsigned char)0;
        V typed;
        if (k && IsExactNumberKind(k) && detail::TypedCoerce(k, start, typed)) start = typed;
        else if (const Int64* p = start.IntValuePtr(); p && p->kind == IntKind::Lit) start = V::Int(p->v, IntKind::I32);
        (*o.AsMap())["value"] = start;
        return o;
    }, Arity::Between(1, 2));
    const std::string T = kAtomic;
    m.Method(T, "Load", [](Args& a) {
        auto self = Self(a, kAtomic);
        const std::string o = OrderName(a, 1);
        if (o == "Release" || o == "AcqRel") throw PanicError("an Atomic load cannot take Order.Release or Order.AcqRel", 0);
        return (*self)["value"];
    }, Arity::Exactly(2));
    m.Method(T, "Store", [](Args& a) {
        auto self = Self(a, kAtomic);
        const std::string o = OrderName(a, 2);
        if (o == "Acquire" || o == "AcqRel") throw PanicError("an Atomic store cannot take Order.Acquire or Order.AcqRel", 0);
        (*self)["value"] = AtomicValue(a, self, 1);
        return V{};
    }, Arity::Exactly(3));
    m.Method(T, "Exchange", [](Args& a) {
        auto self = Self(a, kAtomic);
        OrderName(a, 2);
        V old = (*self)["value"];
        (*self)["value"] = AtomicValue(a, self, 1);
        return old;
    }, Arity::Exactly(3));
    m.Method(T, "CompareExchange", [](Args& a) {   // the value seen; desired stored when it was the one expected
        auto self = Self(a, kAtomic);
        OrderName(a, 3);
        V old = (*self)["value"];
        if (ValuesEqual(old, AtomicValue(a, self, 1))) (*self)["value"] = AtomicValue(a, self, 2);
        return old;
    }, Arity::Exactly(4));
    m.Method(T, "Add", [](Args& a) { return AtomicBits(a, '+'); }, Arity::Exactly(3));
    m.Method(T, "Sub", [](Args& a) { return AtomicBits(a, '-'); }, Arity::Exactly(3));
    m.Method(T, "And", [](Args& a) { return AtomicBits(a, '&'); }, Arity::Exactly(3));
    m.Method(T, "Or", [](Args& a) { return AtomicBits(a, '|'); }, Arity::Exactly(3));
    m.Method(T, "Xor", [](Args& a) { return AtomicBits(a, '^'); }, Arity::Exactly(3));
}

} // namespace libmod

void InstallLibraryModules(Interpreter& in) {
    using namespace libmod;
    InstallMath(in);
    InstallText(in);
    InstallBase64(in);
    InstallAsync(in);
    InstallSync(in);
    InstallRandom(in);
    InstallTime(in);
    InstallJson(in);
    InstallLogModule(in);
    InstallSet(in);
    InstallListMethods(in);
    InstallStringConstructor(in);
    InstallMoreCollections(in);
    { ModuleBuilder collections{in, "collections"}; }   // `import okay.collections`: the prelude's names (design note 242)
    InstallDataModules(in);
    InstallDynamic(in);
}

} // namespace okayscript
