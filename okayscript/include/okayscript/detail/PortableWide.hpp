#pragma once
// A 128-bit whole number in standard C++, for compilers with no `__int128` (MSVC): two 64-bit halves in two's
// complement. detail/TypedNumbers.hpp uses it as `Wide` and `UWide` there, and the compiler's own type everywhere else;
// it has the operations that model needs, with the results `__int128` gives (okayscript/tests/test_wide.cpp compares
// them). Written for this project from two's complement arithmetic, schoolbook multiplication and binary long division.
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace okayscript {
namespace detail {

template <bool Signed> class PortableWide {
    using U64 = std::uint64_t;
    template <class T> using IfWhole = std::enable_if_t<std::is_integral<T>::value, int>;
    template <class T> using IfReal = std::enable_if_t<std::is_floating_point<T>::value, int>;
    U64 lo = 0, hi = 0;

    static PortableWide Of(U64 high, U64 low) { PortableWide r; r.hi = high; r.lo = low; return r; }
    PortableWide Magnitude() const { return IsNegative() ? -*this : *this; }   // read as unsigned: the lowest value too
    static bool Below(const PortableWide& a, const PortableWide& b) { return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo; }
    // n / d without signs, d not 0; the remainder in rem
    static PortableWide Divide(const PortableWide& n, const PortableWide& d, PortableWide& rem) {
        if (n.hi == 0 && d.hi == 0) { rem = Of(0, n.lo % d.lo); return Of(0, n.lo / d.lo); }
        PortableWide q;
        rem = PortableWide();
        for (int bit = 127; bit >= 0; --bit) {
            const bool carry = (rem.hi >> 63) != 0;   // the remainder needs a 129th bit when d is above 2^127
            rem = rem << 1;
            rem.lo |= (bit >= 64 ? n.hi >> (bit - 64) : n.lo >> bit) & 1;
            q = q << 1;
            if (carry || !Below(rem, d)) { rem = rem - d; q.lo |= 1; }
        }
        return q;
    }

public:
    PortableWide() = default;
    template <class T, IfWhole<T> = 0> PortableWide(T v)
        : lo(static_cast<U64>(v)), hi(std::is_signed<T>::value && v < T(0) ? ~U64(0) : 0) {}
    explicit PortableWide(const PortableWide<!Signed>& o) : lo(o.Low()), hi(o.High()) {}
    /// The whole part of d, which must be within the type's range, as for `(__int128)d`.
    template <class T, IfReal<T> = 0> explicit PortableWide(T v) {
        const double m = std::floor(std::fabs(static_cast<double>(v)));
        hi = static_cast<U64>(m / 18446744073709551616.0);   // 2^64: exact, a power of two
        lo = static_cast<U64>(m - static_cast<double>(hi) * 18446744073709551616.0);
        if (v < T(0)) *this = -*this;
    }

    U64 Low() const { return lo; }
    U64 High() const { return hi; }
    bool IsNegative() const { return Signed && (hi >> 63) != 0; }

    explicit operator bool() const { return (lo | hi) != 0; }
    template <class T, IfWhole<T> = 0> explicit operator T() const { return static_cast<T>(lo); }
    /// The nearest double, ties to even: 63 bits and a sticky bit, converted as a signed number (IEEE 754 rounds it).
    explicit operator double() const {
        PortableWide<false> m(Magnitude());
        int shift = 0;
        while (m.High() != 0 || (m.Low() >> 63) != 0) { m = (m >> 1) | (m & 1); ++shift; }
        const double d = std::ldexp(static_cast<double>(static_cast<std::int64_t>(m.Low())), shift);
        return IsNegative() ? -d : d;
    }

    PortableWide operator-() const { return Of(~hi + (lo == 0 ? 1 : 0), ~lo + 1); }
    PortableWide operator~() const { return Of(~hi, ~lo); }

    friend PortableWide operator+(const PortableWide& a, const PortableWide& b) {
        const U64 low = a.lo + b.lo;
        return Of(a.hi + b.hi + (low < a.lo ? 1 : 0), low);
    }
    friend PortableWide operator-(const PortableWide& a, const PortableWide& b) {
        return Of(a.hi - b.hi - (a.lo < b.lo ? 1 : 0), a.lo - b.lo);
    }
    /// The product's low 128 bits, from 32-bit digits.
    friend PortableWide operator*(const PortableWide& a, const PortableWide& b) {
        const U64 kDigit = 0xFFFFFFFFu;
        const U64 x[4] = {a.lo & kDigit, a.lo >> 32, a.hi & kDigit, a.hi >> 32};
        const U64 y[4] = {b.lo & kDigit, b.lo >> 32, b.hi & kDigit, b.hi >> 32};
        U64 r[4] = {0, 0, 0, 0};
        for (int i = 0; i < 4; ++i) {
            U64 carry = 0;
            for (int j = 0; i + j < 4; ++j) {
                const U64 t = x[i] * y[j] + r[i + j] + carry;   // at most 2^64 - 1
                r[i + j] = t & kDigit;
                carry = t >> 32;
            }
        }
        return Of(r[2] | (r[3] << 32), r[0] | (r[1] << 32));
    }
    /// Toward zero, b not 0.
    friend PortableWide operator/(const PortableWide& a, const PortableWide& b) {
        PortableWide rem;
        const PortableWide q = Divide(a.Magnitude(), b.Magnitude(), rem);
        return a.IsNegative() != b.IsNegative() ? -q : q;
    }
    /// The remainder of that division: the sign of a.
    friend PortableWide operator%(const PortableWide& a, const PortableWide& b) {
        PortableWide rem;
        Divide(a.Magnitude(), b.Magnitude(), rem);
        return a.IsNegative() ? -rem : rem;
    }
    PortableWide& operator/=(const PortableWide& b) { return *this = *this / b; }
    friend PortableWide operator&(const PortableWide& a, const PortableWide& b) { return Of(a.hi & b.hi, a.lo & b.lo); }
    friend PortableWide operator|(const PortableWide& a, const PortableWide& b) { return Of(a.hi | b.hi, a.lo | b.lo); }
    friend PortableWide operator^(const PortableWide& a, const PortableWide& b) { return Of(a.hi ^ b.hi, a.lo ^ b.lo); }
    /// Shifts by 0 to 127; to the right, a signed number keeps its sign.
    friend PortableWide operator<<(const PortableWide& a, int n) {
        if (n == 0) return a;
        return n >= 64 ? Of(a.lo << (n - 64), 0) : Of((a.hi << n) | (a.lo >> (64 - n)), a.lo << n);
    }
    friend PortableWide operator>>(const PortableWide& a, int n) {
        if (n == 0) return a;
        const U64 fill = a.IsNegative() ? ~U64(0) : 0;
        if (n == 64) return Of(fill, a.hi);
        if (n > 64) return Of(fill, (a.hi >> (n - 64)) | (fill << (128 - n)));
        return Of((a.hi >> n) | (fill << (64 - n)), (a.lo >> n) | (a.hi << (64 - n)));
    }

    friend bool operator==(const PortableWide& a, const PortableWide& b) { return a.lo == b.lo && a.hi == b.hi; }
    friend bool operator!=(const PortableWide& a, const PortableWide& b) { return !(a == b); }
    friend bool operator<(const PortableWide& a, const PortableWide& b) {
        return a.IsNegative() != b.IsNegative() ? a.IsNegative() : Below(a, b);
    }
    friend bool operator>(const PortableWide& a, const PortableWide& b) { return b < a; }
    friend bool operator<=(const PortableWide& a, const PortableWide& b) { return !(b < a); }
    friend bool operator>=(const PortableWide& a, const PortableWide& b) { return !(a < b); }
};

/// a * b in r; true when the product is outside the signed 128-bit range (as `__builtin_mul_overflow`).
inline bool MulOverflows(const PortableWide<true>& a, const PortableWide<true>& b, PortableWide<true>& r) {
    r = a * b;
    if (!a || !b) return false;
    const PortableWide<true> lowest = PortableWide<true>(1) << 127;
    if ((a == -1 && b == lowest) || (b == -1 && a == lowest)) return true;
    return r / b != a;
}

} // namespace detail
} // namespace okayscript
