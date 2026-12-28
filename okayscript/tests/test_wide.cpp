// The 128-bit whole numbers of the typed number model where the compiler has none (detail/PortableWide.hpp, MSVC):
// fixed answers worked out by hand, every operation against the compiler's own __int128 where there is one, and the
// number scripts of native/tests/both (their recorded output is the native compiler's) on whichever type this build uses.
#include "TestKit.hpp"
#include "okayscript/detail/PortableWide.hpp"
#include <fstream>
#include <vector>

using S = okayscript::detail::PortableWide<true>;
using U = okayscript::detail::PortableWide<false>;
using okayscript::detail::MulOverflows;

namespace {
std::string Hex(std::uint64_t high, std::uint64_t low) {
    std::ostringstream s;
    s << std::hex << high << ":" << low;
    return s.str();
}
template <bool B> std::string Hex(const okayscript::detail::PortableWide<B>& v) { return Hex(v.High(), v.Low()); }

std::string ReadFile(const std::string& path) {
    std::ifstream f(path);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

#if defined(__SIZEOF_INT128__)
__extension__ typedef __int128 I128;
__extension__ typedef unsigned __int128 U128;
std::string Hex(I128 v) { return Hex((std::uint64_t)((U128)v >> 64), (std::uint64_t)(U128)v); }
std::string Hex(U128 v) { return Hex((std::uint64_t)(v >> 64), (std::uint64_t)v); }

template <class P, class N> void CompareWith(const std::vector<std::uint64_t>& parts) {
    std::vector<P> ps;
    std::vector<N> ns;
    for (std::uint64_t h : parts)
        for (std::uint64_t l : parts) {
            ps.push_back((P(h) << 64) | P(l));
            ns.push_back((N)(((U128)h << 64) | l));
        }
    long wrong = 0;
    for (std::size_t i = 0; i < ps.size(); ++i) {
        const P& a = ps[i];
        const N x = ns[i];
        wrong += Hex(~a) != Hex((N)~x);
        wrong += Hex(-a) != Hex((N)((U128)0 - (U128)x));
        wrong += (double)a != (double)x;
        wrong += (bool)a != (bool)x;
        wrong += (std::int64_t)a != (std::int64_t)x;
        for (int n = 0; n < 128; ++n) {
            wrong += Hex(a << n) != Hex((N)((U128)x << n));
            wrong += Hex(a >> n) != Hex((N)(x >> n));
        }
        for (std::size_t j = 0; j < ps.size(); ++j) {
            const P& b = ps[j];
            const N y = ns[j];
            wrong += (a + b).Low() != (std::uint64_t)((U128)x + (U128)y) || Hex(a + b) != Hex((N)((U128)x + (U128)y));
            wrong += Hex(a - b) != Hex((N)((U128)x - (U128)y));
            wrong += Hex(a * b) != Hex((N)((U128)x * (U128)y));
            wrong += Hex(a & b) != Hex((N)(x & y)) || Hex(a | b) != Hex((N)(x | y)) || Hex(a ^ b) != Hex((N)(x ^ y));
            wrong += (a < b) != (x < y) || (a > b) != (x > y) || (a <= b) != (x <= y) || (a >= b) != (x >= y);
            wrong += (a == b) != (x == y) || (a != b) != (x != y);
            const bool lowestByMinusOne = N(-1) < N(0) && y == N(-1) && (U128)x == (U128)1 << 127;   // no such quotient
            if (y != 0 && !lowestByMinusOne) wrong += Hex(a / b) != Hex((N)(x / y)) || Hex(a % b) != Hex((N)(x % y));
        }
    }
    CHECK_EQ(wrong, 0L);
}
#endif
} // namespace

int main() {
    const std::uint64_t top = ~std::uint64_t(0);

    TEST("fixed answers");
    CHECK_EQ(Hex(S(-1)), Hex(top, top));
    CHECK_EQ(Hex(S(top)), Hex(0, top));
    CHECK_EQ(Hex(S(top) + 1), Hex(1, 0));
    CHECK_EQ(Hex(S(0) - 1), Hex(top, top));
    CHECK_EQ(Hex(U(top) * U(top)), Hex(top - 1, 1));   // (2^64 - 1)^2 = 2^128 - 2^65 + 1
    CHECK_EQ(Hex(S(INT64_MIN) * S(INT64_MIN)), Hex(std::uint64_t(1) << 62, 0));
    CHECK_EQ((std::int64_t)(S(-7) / 2), (std::int64_t)-3);
    CHECK_EQ((std::int64_t)(S(-7) % 2), (std::int64_t)-1);
    CHECK_EQ((std::int64_t)(S(7) / -2), (std::int64_t)-3);
    CHECK_EQ(Hex((S(1) << 100) / (S(1) << 70)), Hex(0, std::uint64_t(1) << 30));
    CHECK_EQ(Hex(~U(0) / 10), Hex(0x1999999999999999u, 0x9999999999999999u));
    CHECK_EQ(Hex(~U(0) % ((U(1) << 127) + 1)), Hex(top >> 1, top - 1));   // the divisor above 2^127
    CHECK_EQ(Hex(S(-8) >> 1), Hex(top, top - 3));
    CHECK_EQ(Hex(U(S(-8)) >> 65), Hex(0, top >> 1));
    CHECK(S(-1) < S(0));
    CHECK(U(S(-1)) > U(0));

    TEST("to and from floating point: whole part, ties to even");
    CHECK_EQ((double)S(top), 18446744073709551616.0);
    CHECK_EQ((double)S(9007199254740993), 9007199254740992.0);
    CHECK_EQ((double)S(-9007199254740995), -9007199254740996.0);
    CHECK_EQ((double)S(std::uint64_t(0x8000000000000401)), 9223372036854777856.0);   // just above a tie: up
    CHECK_EQ((double)S(std::uint64_t(0x8000000000000400)), 9223372036854775808.0);   // the tie: even
    CHECK_EQ(Hex(S(-1.8e19)), Hex(S(0) - S(std::uint64_t(18000000000000000000u))));
    CHECK_EQ(Hex(S(2.9)), Hex(0, 2));
    CHECK_EQ(Hex(S(-0.5)), Hex(0, 0));

    TEST("a product past the signed range is found");
    S r;
    const S lowest = S(1) << 127;
    CHECK(!MulOverflows(S(INT64_MIN), S(top), r));
    CHECK(MulOverflows(S(top), S(top), r));
    CHECK(MulOverflows(lowest, -1, r));
    CHECK(MulOverflows(-1, lowest, r));
    CHECK(!MulOverflows(lowest, 1, r));
    CHECK_EQ(Hex(r), Hex(lowest));
    CHECK(!MulOverflows(lowest, 0, r));

#if defined(__SIZEOF_INT128__)
    TEST("every operation gives what the compiler's own 128-bit numbers give");
    const std::vector<std::uint64_t> parts = {0, 1, 2, 10, 0x7FFFFFFF, 0xFFFFFFFF, 0x100000000, 0x123456789ABCDEF1,
                                              0x7FFFFFFFFFFFFFFF, 0x8000000000000000, 0x8000000000000401, top - 1, top};
    CompareWith<S, I128>(parts);
    CompareWith<U, U128>(parts);
    long wrong = 0;
    for (std::uint64_t h : parts) for (std::uint64_t l : parts) for (std::uint64_t k : parts) for (std::uint64_t m : parts) {
        I128 want = 0;
        const bool over = __builtin_mul_overflow((I128)(((U128)h << 64) | l), (I128)(((U128)k << 64) | m), &want);
        const bool got = MulOverflows((S(h) << 64) | S(l), (S(k) << 64) | S(m), r);
        wrong += over != got || Hex(r) != Hex(want);
    }
    CHECK_EQ(wrong, 0L);
#endif

    TEST("the number scripts print what the native compiler's programs print");
    for (const char* name : {"agree/lib_math_checked", "agree/math_overflow_tests", "agree/wrapping_operators", "agree/shifts",
                             "agree/shift_left_drops_bits", "agree/shift_right_signed_unsigned", "agree/as_conversions",
                             "agree/cast_double_to_int", "agree/long_min_literal", "agree/unsigned_long_max", "agree/hex_large",
                             "agree/sized_types_keep_range", "agree/sync_atomics", "agree/generic_functions", "panic/int_add_overflow",
                             "panic/long_multiply", "panic/long_negation", "panic/long_division_by_zero"}) {
        const std::string path = std::string(OKS_BOTH_CASES) + "/" + name;
        const std::string source = ReadFile(path + ".okay"), want = ReadFile(path + ".out");
        CHECK(!source.empty() && !want.empty());
        okayscript::Interpreter in;
        okayscript::InstallStandardLibrary(in);
        in.GetLimits().nativeNumbers = true;
        std::ostringstream out;
        in.SetOutput(&out);
        try {
            in.Run(source, std::string(name) + ".okay");
        } catch (const okayscript::PanicError& e) {
            out << "panic: " << e.what() << "\n";
        } catch (const std::exception& e) {
            out << name << ": " << e.what() << "\n";
        }
        CHECK_EQ(out.str(), want);
    }
    TEST_RESULT();
}
