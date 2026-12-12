#pragma once
// What the script VM's library modules share (StdlibModules.cpp: the modules any script may import; StdlibSystem.cpp:
// okay.fs, okay.os and okay.os.cmdline, for the command line only): typed results, argument reads, the library's enum
// errors and `ref` arguments, and the module builder (LANGUAGE_COMPLETENESS U-16, design notes 178 and 182). Our own code.
#include "okayscript/Stdlib.hpp"
#include "okayscript/CoreBuiltins.hpp"
#include "okayscript/detail/Support.hpp"
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace okayscript {

// okay.math's transcendental functions as okay.math's own compiled code (L-46, design note 235): src/MathKernels.okay
// exports them (okay_vm_math_<Name>_d and _f), and src/MathKernels.cpp gives their addresses. The order here is the
// table's; the second name is the C library's function, used by builds that cannot make the object (MathKernels.cpp).
// A build of okayscript made before that object exists (the bootstrap compiler that writes it) has no table.
#define OKAYSCRIPT_MATH_KERNELS_1(X) X(Exp, exp) X(Exp2, exp2) X(Log, log) X(Log2, log2) X(Log10, log10) X(Sin, sin) \
    X(Cos, cos) X(Tan, tan) X(Asin, asin) X(Acos, acos) X(Atan, atan) X(Sinh, sinh) X(Cosh, cosh) X(Tanh, tanh) \
    X(Asinh, asinh) X(Acosh, acosh) X(Atanh, atanh) X(Cbrt, cbrt) X(Expm1, expm1) X(Log1p, log1p) X(Erf, erf) \
    X(Erfc, erfc) X(Gamma, tgamma) X(LogGamma, lgamma)
#define OKAYSCRIPT_MATH_KERNELS_2(X) X(Pow, pow) X(Atan2, atan2) X(Hypot, hypot)
#define OKAYSCRIPT_MATH_COUNT(N, C) +1
struct MathKernelTable {
    double (*d1[0 OKAYSCRIPT_MATH_KERNELS_1(OKAYSCRIPT_MATH_COUNT)])(double);
    float (*f1[0 OKAYSCRIPT_MATH_KERNELS_1(OKAYSCRIPT_MATH_COUNT)])(float);
    double (*d2[0 OKAYSCRIPT_MATH_KERNELS_2(OKAYSCRIPT_MATH_COUNT)])(double, double);
    float (*f2[0 OKAYSCRIPT_MATH_KERNELS_2(OKAYSCRIPT_MATH_COUNT)])(float, float);
};
/// The table, or nullptr in a build without the compiled okay.math (src/MathKernels.cpp, OKAYSCRIPT_NO_MATH_KERNELS).
const MathKernelTable* LinkedMathKernels();

namespace libmod {

using V = Value;
using U64 = std::uint64_t;

// Constants are typed values whatever the model (they are made before it is on).
// ---- typed values (the typed number model of `okayscript script`; with it off, the engine's rules: a 64-bit whole
// number and a 32-bit float)
inline V Typed(std::int64_t v, IntKind k) { return detail::TypedNumbersOn() ? V::Int(v, k) : V::Int(v); }
inline V Long(std::int64_t v) { return Typed(v, IntKind::I64); }
inline V Int(std::int64_t v) { return Typed(v, IntKind::I32); }
inline V ULong(U64 v) { return Typed((std::int64_t)v, IntKind::U64); }
inline V UInt(std::uint32_t v) { return Typed((std::int64_t)v, IntKind::U32); }
inline V Real(double d, bool f32) {
    return detail::TypedNumbersOn() ? V::MakeReal(d, f32 ? RealKind::F32 : RealKind::F64) : V{(float)d};
}

// Argument i as a float or double (okay.math's `T: Floating`): a whole number is refused, as natively.
inline double FloatArg(Args& a, std::size_t i, bool& f32) {
    if (i < a.Size()) {
        if (const okayscript::Real* r = a[i].RealPtr()) { f32 = r->kind == RealKind::F32; return r->v; }
        if (const float* f = a[i].NumberPtr()) { f32 = false; return *f; }   // a number of the engine's rules
    }
    if (i >= a.Size()) a.Fail("argument " + std::to_string(i + 1) + " is missing (a float or double)");
    a.Fail("argument " + std::to_string(i + 1) + " must be a float or double, got " +
           (a[i].IsNumber() ? std::string("a whole number") : std::string(detail::ValueKindName(a[i]))));
}
// Argument i as a whole number (any whole-number type; an unsigned long keeps its bits).
inline std::int64_t IntArg(Args& a, std::size_t i) {
    if (i < a.Size()) {
        if (const std::int64_t* p = detail::IntOf(a[i])) return *p;
        if (const float* f = a[i].NumberPtr()) if (*f == std::floor(*f)) return (std::int64_t)*f;
    }
    if (i >= a.Size()) a.Fail("argument " + std::to_string(i + 1) + " is missing (a whole number)");
    a.Fail("argument " + std::to_string(i + 1) + " must be a whole number, got " + detail::ValueKindName(a[i]));
}
inline std::int64_t IntOr(Args& a, std::size_t i, std::int64_t dflt) { return i < a.Size() ? IntArg(a, i) : dflt; }
inline std::int64_t FieldInt(const Value::MapRef& m, const char* k) {
    auto it = m->find(k);
    if (it == m->end()) return 0;
    if (const std::int64_t* p = detail::IntOf(it->second)) return *p;
    return (std::int64_t)it->second.AsNumber();
}
inline Value::MapRef Self(Args& a, const char* type) {
    auto m = a.Size() ? a[0].AsMap() : nullptr;
    if (!m || !m->count("__lib") || (*m)["__lib"].AsString() != type) a.Fail(std::string("needs a ") + type);
    return m;
}
// A library object; `copies`: natively a plain value (a struct of numbers), so it is copied where it is kept, as a
// program's struct is (Runtime CopyStruct)
inline V Object(const char* type, bool copies = false) {
    V o = V::MakeMap();
    (*o.AsMap())["__lib"] = V{std::string(type)};
    if (copies) (*o.AsMap())["__copies"] = V{true};
    return o;
}
// The number kind of a typed whole number (an untyped literal: int, as natively).
inline IntKind KindOf(const V& v) {
    const Int64* p = v.IntValuePtr();
    return !p || p->kind == IntKind::Lit || p->kind == IntKind::Legacy ? IntKind::I32 : p->kind;
}
inline bool IsUnsigned(IntKind k) { return k == IntKind::U8 || k == IntKind::U16 || k == IntKind::U32 || k == IntKind::U64 || k == IntKind::Char; }

// ---- errors and `ref` arguments (design note 182)
// An enum case of the library's (text.ParseError.NotANumber): in the typed number model a value that prints its name,
// as the parser's `__enum` makes for a program's own enums; under the engine's rules its number.
inline V EnumCase(const std::string& type, const std::string& name, std::int64_t value) {
    if (!detail::TypedNumbersOn()) return V{(float)value};
    V m = V::MakeMap();
    auto& mp = *m.AsMap();
    mp["__enum"] = V{type};
    mp["name"] = V{name};
    mp["value"] = V::Int(value, IntKind::I32);
    return m;
}
// The cases of an enum as a module constant: `text.ParseError.NotANumber`.
inline V EnumConst(const std::string& type, const std::vector<std::string>& names) {
    V m = V::MakeMap();
    for (std::size_t i = 0; i < names.size(); ++i) (*m.AsMap())[names[i]] = EnumCase(type, names[i], (std::int64_t)i);
    return m;
}
// Throw that case as the function's typed error: `F(x) catch v` and `catch (E e)` take it, as natively.
[[noreturn]] inline void ThrowCase(const std::string& type, const std::vector<std::string>& names, std::size_t which) {
    throw ThrownError<V>(EnumCase(type, names[which], (std::int64_t)which), 0);
}
// Argument i given as `ref x`: the value x holds (natively OS2048 without `ref`).
inline V RefIn(Args& a, std::size_t i) {
    auto m = i < a.Size() ? a[i].AsMap() : nullptr;
    if (!m || !m->count("__ref"))
        a.Fail("error OS2048: argument " + std::to_string(i + 1) + " is a `ref` parameter: write `ref` before it");
    return (*m)["__ref"];
}
// The result of a function with `ref` parameters: `ret`, and each changed argument's last value (the caller's code
// writes them into its places, design note 139).
inline V RefReturn(Args& a, V ret, std::initializer_list<std::pair<std::size_t, V>> outs) {
    V list = V::MakeArray();
    list.AsArray()->resize(a.Size());
    for (const auto& o : outs) if (o.first < a.Size()) (*list.AsArray())[o.first] = o.second;
    return detail::RefResult(std::move(ret), std::move(list));
}

inline V Marked(const std::string& mod) { V m = V::MakeMap(); (*m.AsMap())["__okay"] = V{mod}; return m; }
// A module's value: the name of each function, and its constants ("__okay": the module's name, for messages).
struct ModuleBuilder {
    Interpreter& in;
    std::string mod;
    V exports = Marked(mod);
    void Fn(const std::string& name, NativeFn fn, Arity arity) {
        const std::string full = "okay." + mod + "." + name;
        in.Define(full, std::move(fn), arity);
        V f = V::MakeMap();
        (*f.AsMap())["__fn"] = V{full};
        (*exports.AsMap())[name] = f;
    }
    void Const(const std::string& name, const V& v) { (*exports.AsMap())[name] = v; }
    void Method(const std::string& type, const std::string& name, NativeFn fn, Arity arity) {
        in.Define(type + "." + name, std::move(fn), arity);
    }
    ~ModuleBuilder() {
        auto& lib = in.Rt().library;
        if (!lib) lib = std::make_shared<std::map<std::string, V>>();
        (*lib)[mod] = exports;
    }
};

} // namespace libmod
} // namespace okayscript
