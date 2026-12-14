#pragma once
// The typed number model of `okayscript script` (Limits::nativeNumbers; LANGUAGE_COMPLETENESS U-1): whole numbers with
// the native compiler's types (signed char, short, int, long and their unsigned forms, char) and IEEE floats of 64 and
// 32 bits, with the native compiler's rules, so a program prints the same through `okayscript run` and `okayscript
// script`:
//   - a literal takes the type of the typed number beside it (`long a ...; a + 1`), or of the variable it is stored in;
//     in an untyped variable a whole number is an int and a float a double; two literals work exactly first, as the
//     native compiler folds them (`long x = 2147483647 + 1` is 2147483648);
//   - two typed numbers of one sign give the wider type; a typed whole number beside a float gives a double;
//   - + - * and negation outside the type's range, and MIN / -1, are a panic ("integer overflow in int addition"); x / 0
//     and x % 0 are a panic ("division by zero", "remainder by zero"); a shift by a count outside 0 to the width is a
//     panic ("shift past the width of int (count 40)"); bits shifted out of the width are dropped;
//   - float maths are IEEE 754 (x / 0.0 is inf or nan); a float stays rounded to 32 bits;
//   - a value stored in a typed variable must fit its type ("3000000000 does not fit in int").
// Where the native compiler refuses a mix (an int with an unsigned int, an int variable with a float), this model does
// not check it yet (the script checker is step 7 of the unification); it gives the wider or the double result.
// It needs a compiler with 128-bit integers (GCC, Clang, MinGW); built with one that has none, it is not there (the
// engine's rules run). Written for this project from the native compiler's rules (okayscript/native/src/Check.cpp: Unify and Binary; its
// panic messages) and IEEE 754; only the standalone value (okayscript::Value) has these numbers.
#include "okayscript/Environment.hpp"
#include "okayscript/Error.hpp"
#include "okayscript/Token.hpp"
#include "okayscript/Value.hpp"
#include <cmath>
#include <cstdint>
#include <string>

namespace okayscript {
namespace detail {

/// Whether the typed number model is on for the code being compiled and run on this thread (LimitScope sets it from
/// Limits::nativeNumbers for each Run and Call; the CLI's `--compile` sets it while it compiles).
inline bool& TypedNumbersOn() { thread_local bool on = false; return on; }
/// Turns the typed number model on or off for a scope, and back to what it was after.
struct TypedNumbersScope {
    bool saved;
    explicit TypedNumbersScope(bool on) : saved(TypedNumbersOn()) { TypedNumbersOn() = on; }
    ~TypedNumbersScope() { TypedNumbersOn() = saved; }
    TypedNumbersScope(const TypedNumbersScope&) = delete;
    TypedNumbersScope& operator=(const TypedNumbersScope&) = delete;
};

#if defined(__SIZEOF_INT128__)   // GCC, Clang and MinGW (every compiler the okayscript command is built with)
using Wide = __int128;   // every value of every whole-number type, and their sums and differences

struct IntInfo { const char* name; int bits; bool isSigned; };
inline IntInfo InfoOf(IntKind k) {
    switch (k) {
        case IntKind::I8: return {"signed char", 8, true};
        case IntKind::I16: return {"short", 16, true};
        case IntKind::I32: return {"int", 32, true};
        case IntKind::U8: return {"unsigned char", 8, false};
        case IntKind::U16: return {"unsigned short", 16, false};
        case IntKind::U32: return {"unsigned int", 32, false};
        case IntKind::U64: return {"unsigned long", 64, false};
        case IntKind::Char: return {"char", 32, false};
        default: return {"long", 64, true};   // I64, Legacy and Lit (a literal is worked out in 64 bits)
    }
}
inline Wide MinOf(IntKind k) { const IntInfo i = InfoOf(k); return i.isSigned ? -((Wide)1 << (i.bits - 1)) : 0; }
inline Wide MaxOf(IntKind k) {
    const IntInfo i = InfoOf(k);
    if (k == IntKind::Char) return 0x10FFFF;
    return i.isSigned ? ((Wide)1 << (i.bits - 1)) - 1 : ((Wide)1 << i.bits) - 1;
}
inline bool Fits(Wide v, IntKind k) {
    if (k == IntKind::Char) return v >= 0 && v <= 0x10FFFF && !(v >= 0xD800 && v <= 0xDFFF);
    return v >= MinOf(k) && v <= MaxOf(k);
}
/// v cut to the type's width (two's complement), as its value.
inline Wide WrapTo(Wide v, IntKind k) {
    const IntInfo i = InfoOf(k);
    const unsigned __int128 mask = i.bits >= 64 ? (unsigned __int128)UINT64_MAX : (((unsigned __int128)1 << i.bits) - 1);
    unsigned __int128 u = (unsigned __int128)v & mask;
    if (i.isSigned && (u >> (i.bits - 1)) & 1) return (Wide)u - ((Wide)1 << i.bits);
    return (Wide)u;
}
inline std::string Dec(Wide v) {
    if (v == 0) return "0";
    const bool neg = v < 0;
    unsigned __int128 u = neg ? (unsigned __int128)0 - (unsigned __int128)v : (unsigned __int128)v;
    std::string s;
    while (u) { s.insert(s.begin(), (char)('0' + (int)(u % 10))); u /= 10; }
    return neg ? "-" + s : s;
}
inline Value MakeTypedInt(Wide v, IntKind k) { return Value::Int((std::int64_t)(std::uint64_t)(unsigned __int128)v, k); }
[[noreturn]] inline void DoesNotFit(Wide v, IntKind k) { throw RuntimeError(Dec(v) + " does not fit in " + InfoOf(k).name, 0); }
[[noreturn]] inline void Overflow(IntKind k, const char* what) {
    throw PanicError(std::string("integer overflow in ") + InfoOf(k).name + " " + what, 0);
}
inline const char* OpWord(Tok op) {
    switch (op) {
        case Tok::Plus: return "addition"; case Tok::Minus: return "subtraction"; case Tok::Star: return "multiplication";
        case Tok::Slash: return "division"; case Tok::Percent: return "remainder"; default: return "arithmetic";
    }
}

/// A number as the model sees it. A legacy whole number, and an engine float with no fraction, act as whole-number
/// literals (they take the type beside them); an engine float with a fraction acts as a float literal.
struct Num {
    bool real = false;
    Wide i = 0;
    double d = 0.0;
    IntKind ik = IntKind::Lit;
    RealKind rk = RealKind::Lit;
};
inline bool ToNum(const Value& v, Num& out) {
    if (const Int64* x = v.IntValuePtr()) {
        out.real = false;
        out.ik = x->kind == IntKind::Legacy ? IntKind::Lit : x->kind;
        out.i = x->kind == IntKind::U64 ? (Wide)(std::uint64_t)x->v : (Wide)x->v;
        return true;
    }
    if (const Real* r = v.RealPtr()) { out.real = true; out.d = r->v; out.rk = r->kind; return true; }
    if (const float* f = v.NumberPtr()) {
        if (*f == std::floor(*f) && std::fabs(*f) < 9.0e15f) { out.real = false; out.ik = IntKind::Lit; out.i = (Wide)*f; }
        else { out.real = true; out.rk = RealKind::Lit; out.d = *f; }
        return true;
    }
    if (auto m = v.AsMap()) {   // an enum's case (design note 142): its number, for `as int`, `==` and `match`
        auto e = m->find("__enum");
        if (e != m->end() && !m->count("items")) {   // a case with values is no number (design note 154)
            auto n = m->find("value");
            return n != m->end() && n->second.IntValuePtr() && ToNum(n->second, out);
        }
    }
    return false;
}
inline bool IsCompareOp(Tok op) {
    return op == Tok::Lt || op == Tok::Gt || op == Tok::Le || op == Tok::Ge || op == Tok::Eq || op == Tok::Ne;
}
template <class T> inline bool CompareBy(Tok op, T x, T y) {
    switch (op) {
        case Tok::Lt: return x < y; case Tok::Gt: return x > y; case Tok::Le: return x <= y;
        case Tok::Ge: return x >= y; case Tok::Eq: return x == y; default: return x != y;
    }
}
/// The type two typed whole numbers work in (both typed, or one a literal).
inline IntKind JoinKinds(IntKind a, IntKind b) {
    if (a == IntKind::Lit) return b;
    if (b == IntKind::Lit || a == b) return a;
    if (a == IntKind::Char) return b;   // the native compiler refuses arithmetic on a char; the other side's type
    if (b == IntKind::Char) return a;
    return InfoOf(a).bits >= InfoOf(b).bits ? a : b;   // the wider (a mix of signs is refused natively)
}

/// a op b in the typed model, when either is a typed number; false when this is not number maths (text, a vector, a
/// bool), which the engine's rules then do.
inline bool TypedBinary(Tok op, const Value& a, const Value& b, Value& out) {
    Num x, y;
    if (!ToNum(a, x) || !ToNum(b, y)) return false;
    const bool cmp = IsCompareOp(op);
    if (x.real || y.real) {
        if (!cmp && op != Tok::Plus && op != Tok::Minus && op != Tok::Star && op != Tok::Slash && op != Tok::Percent)
            return false;   // bits and shifts of a float: the native compiler refuses them; the engine's rule
        RealKind k = RealKind::F64;
        const RealKind xk = x.real ? x.rk : RealKind::Lit, yk = y.real ? y.rk : RealKind::Lit;
        const bool xTypedInt = !x.real && x.ik != IntKind::Lit, yTypedInt = !y.real && y.ik != IntKind::Lit;
        if (xTypedInt || yTypedInt) k = RealKind::F64;
        else if (xk == RealKind::Lit && yk == RealKind::Lit) k = RealKind::Lit;
        else if ((xk == RealKind::F32 || xk == RealKind::Lit) && (yk == RealKind::F32 || yk == RealKind::Lit)) k = RealKind::F32;
        double p = x.real ? x.d : (double)x.i, q = y.real ? y.d : (double)y.i;
        if (k == RealKind::F32) { p = (double)(float)p; q = (double)(float)q; }
        if (cmp) { out = Value(CompareBy(op, p, q)); return true; }
        double r = 0.0;
        switch (op) {
            case Tok::Plus: r = p + q; break;
            case Tok::Minus: r = p - q; break;
            case Tok::Star: r = p * q; break;
            case Tok::Slash: r = p / q; break;   // IEEE 754: x / 0.0 is inf, -inf or nan
            default: r = std::fmod(p, q); break;
        }
        out = Value::MakeReal(r, k);
        return true;
    }
    if (cmp) { out = Value(CompareBy(op, x.i, y.i)); return true; }
    const bool shift = op == Tok::Shl || op == Tok::Shr;
    IntKind k = shift ? (x.ik == IntKind::Lit && y.ik != IntKind::Lit ? IntKind::I32 : x.ik) : JoinKinds(x.ik, y.ik);
    if (k != IntKind::Lit) {
        if (x.ik != k && !Fits(x.i, k)) DoesNotFit(x.i, k);
        if (!shift && y.ik != k && !Fits(y.i, k)) DoesNotFit(y.i, k);
    }
    const IntKind range = k == IntKind::Lit ? IntKind::I64 : k;   // two literals: worked out in 64 bits
    Wide r = 0;
    switch (op) {
        case Tok::Plus: r = x.i + y.i; break;
        case Tok::Minus: r = x.i - y.i; break;
        case Tok::Star:
            if (__builtin_mul_overflow(x.i, y.i, &r)) Overflow(range, "multiplication");
            break;
        case Tok::Slash:
            if (y.i == 0) throw PanicError("division by zero", 0);
            r = x.i / y.i;   // toward zero
            break;
        case Tok::Percent:
            if (y.i == 0) throw PanicError("remainder by zero", 0);
            if (InfoOf(range).isSigned && x.i == MinOf(range) && y.i == -1) Overflow(range, "remainder");
            r = x.i % y.i;
            break;
        case Tok::BitAnd: out = MakeTypedInt(WrapTo(x.i & y.i, range), k); return true;
        case Tok::BitOr: out = MakeTypedInt(WrapTo(x.i | y.i, range), k); return true;
        case Tok::BitXor: out = MakeTypedInt(WrapTo(x.i ^ y.i, range), k); return true;
        case Tok::Shl:
        case Tok::Shr: {
            const int width = InfoOf(range).bits;
            if (y.i < 0 || y.i >= width)
                throw PanicError("shift past the width of " + std::string(InfoOf(range).name) + " (count " + Dec(y.i) + ")", 0);
            const int n = (int)y.i;
            if (op == Tok::Shl) r = WrapTo((Wide)(((unsigned __int128)WrapTo(x.i, range)) << n), range);
            else r = WrapTo(x.i, range) >> n;   // arithmetic for a signed type; an unsigned value is not negative
            out = MakeTypedInt(r, k);
            return true;
        }
        default: return false;
    }
    if (!Fits(r, range)) Overflow(range, OpWord(op));
    out = MakeTypedInt(r, k);
    return true;
}

/// a +% b, a -% b, a *% b (design note 142, as natively): whole numbers of one type, the result wrapped to that type's
/// width (two literals: an int when both fit, else a long); a float is an error. False when either is no number.
inline bool TypedWrapping(Tok op, const Value& a, const Value& b, Value& out) {
    Num x, y;
    if (!ToNum(a, x) || !ToNum(b, y)) return false;
    if (x.real || y.real) throw RuntimeError("`+%`, `-%` and `*%` wrap whole numbers; a float has no width to wrap at", 0);
    IntKind k = JoinKinds(x.ik, y.ik);
    if (k == IntKind::Lit) k = Fits(x.i, IntKind::I32) && Fits(y.i, IntKind::I32) ? IntKind::I32 : IntKind::I64;
    if (x.ik != k && !Fits(x.i, k)) DoesNotFit(x.i, k);
    if (y.ik != k && !Fits(y.i, k)) DoesNotFit(y.i, k);
    const Wide r = op == Tok::Plus ? x.i + y.i : op == Tok::Minus ? x.i - y.i : x.i * y.i;   // 64 bits each: no overflow
    out = MakeTypedInt(WrapTo(r, k), k);
    return true;
}
/// -v and ~v in the typed model; false when v is no typed number.
inline bool TypedUnary(Tok op, Value& v) {
    Num x;
    if (!v.IsTypedNumber() || !ToNum(v, x)) return false;
    if (x.real) {
        if (op != Tok::Minus) return false;
        v = Value::MakeReal(-x.d, x.rk);
        return true;
    }
    const IntKind range = x.ik == IntKind::Lit ? IntKind::I64 : x.ik;
    if (op == Tok::Minus) {
        if (!Fits(-x.i, range)) Overflow(range, "negation");
        v = MakeTypedInt(-x.i, x.ik);
        return true;
    }
    if (op == Tok::BitNot) { v = MakeTypedInt(WrapTo(~x.i, range), x.ik); return true; }
    return false;
}

/// v for a variable of exact kind `kind` (KI8 ... KChar): converted and range-checked. False when v is no number (the
/// engine's rules then say what may be stored).
inline bool TypedCoerce(unsigned char kind, const Value& v, Value& out) {
    Num x;
    if (!ToNum(v, x)) return false;
    const unsigned char k = (unsigned char)(kind & 0x0F);
    if (k == KF64 || k == KF32) {
        const RealKind rk = k == KF32 ? RealKind::F32 : RealKind::F64;
        out = Value::MakeReal(x.real ? x.d : (double)x.i, rk);
        return true;
    }
    IntKind ik = IntKind::I32;
    switch (k) {
        case KI8: ik = IntKind::I8; break; case KI16: ik = IntKind::I16; break; case KI32: ik = IntKind::I32; break;
        case KI64: ik = IntKind::I64; break; case KU8: ik = IntKind::U8; break; case KU16: ik = IntKind::U16; break;
        case KU32: ik = IntKind::U32; break; case KU64: ik = IntKind::U64; break; case KChar: ik = IntKind::Char; break;
        default: return false;
    }
    Wide w = x.i;
    if (x.real) {   // the native compiler refuses a float here; its whole part, as the engine's rule
        if (!std::isfinite(x.d) || std::fabs(x.d) >= 1.8e19) throw RuntimeError("a float that is not a whole number can't be " +
                                                                                std::string(InfoOf(ik).name), 0);
        w = (Wide)std::trunc(x.d);
    }
    if (!Fits(w, ik)) DoesNotFit(w, ik);
    out = MakeTypedInt(w, ik);
    return true;
}

/// A literal that has no type yet, stored in an untyped variable: a whole number becomes an int (it must fit), a float
/// a double. Anything else is left as it is.
inline void SettleLiteral(Value& v) {
    if (const Int64* x = v.IntValuePtr()) {
        if (x->kind != IntKind::Lit) return;
        if (!Fits((Wide)x->v, IntKind::I32)) DoesNotFit((Wide)x->v, IntKind::I32);
        v = Value::Int(x->v, IntKind::I32);
    } else if (const Real* r = v.RealPtr()) {
        if (r->kind == RealKind::Lit) v = Value::MakeReal(r->v, RealKind::F64);
    }
}

/// `v as <type>` in the typed model (the native compiler's `as`): whole numbers are cut to the target's width, a float
/// to a whole number is cut toward zero and held at the type's limits (NaN is 0), whole numbers to floats round. False
/// when the type is no number type or v no number.
inline bool TypedCast(const std::string& type, const Value& v, Value& out) {
    unsigned char k = TypeKind(type);
    if (!IsExactNumberKind(k)) return false;
    if (v.IsString())   // natively OS2016: `as` does not read a number from text ("abc" gave 0; design note 143)
        throw RuntimeError("error OS2016: cannot convert text to " + type + " with `as` (read a number from text with " +
                           "`parse_int(text)` or `num(text)`)", 0);
    Num x;
    if (!ToNum(v, x)) return false;
    if (k == KF64 || k == KF32) {
        out = Value::MakeReal(x.real ? x.d : (double)x.i, k == KF32 ? RealKind::F32 : RealKind::F64);
        return true;
    }
    Value probe;
    if (!TypedCoerce(k, Value::Int(0, IntKind::Lit), probe)) return false;
    const IntKind ik = probe.IntValuePtr()->kind;
    Wide w = 0;
    if (x.real) {
        if (std::isnan(x.d)) w = 0;
        else if (x.d <= (double)MinOf(ik)) w = MinOf(ik);
        else if (x.d >= (double)MaxOf(ik)) w = MaxOf(ik);
        else w = (Wide)std::trunc(x.d);
    } else if (ik == IntKind::Char) {
        if (!Fits(x.i, IntKind::Char)) throw PanicError(Dec(x.i) + " is not a valid character", 0);
        w = x.i;
    } else {
        w = WrapTo(x.i, ik);
    }
    out = MakeTypedInt(w, ik);
    return true;
}

/// The name of a typed number's type, for messages ("long", "double").
inline std::string TypedName(const Num& n) {
    if (!n.real) return InfoOf(n.ik == IntKind::Lit ? IntKind::I32 : n.ik).name;
    return n.rk == RealKind::F32 ? "float" : "double";
}
/// The type of a typed number that is not a bare literal ("long", "double"), for the exact-type rule of a `ref`
/// argument (design note 139); false for anything else.
inline bool TypedTypeName(const Value& v, std::string& out) {
    Num n;
    if (!ToNum(v, n) || (n.real ? n.rk == RealKind::Lit : n.ik == IntKind::Lit)) return false;
    if (!v.IntValuePtr() && !v.RealPtr()) return false;
    out = TypedName(n);
    return true;
}
/// The two ends of `for i in lo..hi` or `repeat hi` (lo 0) in the typed model, given one type as the native compiler
/// gives them (okayscript/native/src/Check.cpp, RangeType): the type of the end that is not a literal; two literals are
/// an int when both fit, else a long; two different types, a float or a char are refused with its messages. False when
/// neither is a number of the model (the engine's rule then checks them).
inline bool TypedRange(Value& lo, Value& hi, bool repeat) {
    Num a, b;
    const bool na = ToNum(lo, a), nb = ToNum(hi, b);
    if (!na && !nb) return false;
    const char* what = repeat ? "`repeat` needs a whole number of times, found " : "a range walks whole numbers, found ";
    for (const Num* n : {&a, &b}) {
        if ((n == &a && !na) || (n == &b && !nb)) throw RuntimeError(std::string(what) + "something that is no number", 0);
        if (n->real || n->ik == IntKind::Char) throw RuntimeError(what + (n->real ? TypedName(*n) : std::string("char")), 0);
    }
    IntKind k = a.ik == IntKind::Lit ? b.ik : a.ik;
    if (a.ik == IntKind::Lit && b.ik == IntKind::Lit) k = Fits(a.i, IntKind::I32) && Fits(b.i, IntKind::I32) ? IntKind::I32 : IntKind::I64;
    else if (a.ik != IntKind::Lit && b.ik != IntKind::Lit && a.ik != b.ik)
        throw RuntimeError("the two ends of a range have different types (" + TypedName(a) + " and " + TypedName(b) +
                           "): convert one with `as`", 0);
    if (!Fits(a.i, k)) DoesNotFit(a.i, k);
    if (!Fits(b.i, k)) DoesNotFit(b.i, k);
    lo = MakeTypedInt(a.i, k);
    hi = MakeTypedInt(b.i, k);
    return true;
}

#else   // no 128-bit integers (MSVC): the typed number model is not available, the engine's rules run instead
inline bool TypedBinary(Tok, const Value&, const Value&, Value&) { return false; }
inline bool TypedRange(Value&, Value&, bool) { return false; }
inline bool TypedUnary(Tok, Value&) { return false; }
inline bool TypedCoerce(unsigned char, const Value&, Value&) { return false; }
inline void SettleLiteral(Value&) {}
inline bool TypedCast(const std::string&, const Value&, Value&) { return false; }
inline bool TypedTypeName(const Value&, std::string&) { return false; }
inline bool TypedWrapping(Tok, const Value&, const Value&, Value&) { return false; }
#endif

} // namespace detail
} // namespace okayscript
