// char, signed char and unsigned char are three distinct types, and long and long long (and their
// unsigned forms) are distinct types with the same size here ([basic.fundamental] p1-p2, p7):
// overloads, template specializations and type traits tell them apart. Round 36 found two
// overloads of each pair as one symbol defined twice (ostream::operator<<(signed char) and
// operator<<(char); Core/LocArg's LocArg(long) and LocArg(long long)).
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <sstream>
#include <string>
#include <type_traits>

static const char* F(char) { return "char"; }
static const char* F(signed char) { return "schar"; }
static const char* F(unsigned char) { return "uchar"; }
static const char* F(int) { return "int"; }
static const char* F(long) { return "long"; }
static const char* F(long long) { return "llong"; }
static const char* F(unsigned long) { return "ulong"; }
static const char* F(unsigned long long) { return "ullong"; }

template <typename T>
struct Name {
    static const char* Get() { return "other"; }
};
template <>
struct Name<char> {
    static const char* Get() { return "char"; }
};
template <>
struct Name<signed char> {
    static const char* Get() { return "schar"; }
};
template <>
struct Name<long> {
    static const char* Get() { return "long"; }
};
template <>
struct Name<long long> {
    static const char* Get() { return "llong"; }
};

template <typename T>
static const char* Deduce(T) { return Name<T>::Get(); }

struct LocArg {
    std::string text;
    LocArg(long v) : text("L" + std::to_string(v)) {}
    LocArg(long long v) : text("LL" + std::to_string(v)) {}
    LocArg(int v) : text("I" + std::to_string(v)) {}
};

int main() {
    char c = 'a';
    signed char sc = -3;
    unsigned char uc = 200;
    long l = 1;
    long long ll = 2;
    unsigned long ul = 3;
    unsigned long long ull = 4;
    std::printf("%s %s %s %s %s %s %s\n", F(c), F(sc), F(uc), F(l), F(ll), F(ul), F(ull));
    std::printf("%s %s %s %s\n", F(1L), F(1LL), F(1UL), F(1ULL));
    std::printf("%s %s %s\n", F(ll + 1), F(ll * l), F(l + 1));
    std::printf("%s %s %s %s %s\n", Deduce(c), Deduce(sc), Deduce(l), Deduce(ll), Deduce(uc));
    std::int8_t i8 = 5;
    std::int64_t i64 = 6;
    std::printf("%s %s\n", F(i8), F(i64));
    std::printf("%d %d %d %d\n", (int)std::is_same<char, signed char>::value,
                (int)std::is_same<long, long long>::value, (int)std::is_same<signed char, std::int8_t>::value,
                (int)std::is_same<unsigned long long, unsigned long>::value);
    std::printf("%d %d %d\n", (int)sizeof(long long), (int)sizeof(signed char), (int)sizeof(ll + l));
    std::printf("%lld %lld %d %d\n", std::numeric_limits<long long>::max(), std::numeric_limits<long long>::min(),
                (int)std::numeric_limits<signed char>::min(), (int)std::numeric_limits<signed char>::max());
    std::printf("%llu\n", std::numeric_limits<unsigned long long>::max());
    LocArg a(7L), b(8LL), d(9);
    std::printf("%s %s %s\n", a.text.c_str(), b.text.c_str(), d.text.c_str());
    std::ostringstream os;
    os << sc << '|' << (signed char)'x' << '|' << ll << '|' << ull << '|' << c << '|' << uc;
    std::printf("%s\n", os.str().c_str());
    std::printf("%s %s\n", std::to_string(ll).c_str(), std::to_string(ull).c_str());
    unsigned long long big = 18446744073709551615ULL;
    long long neg = -9000000000LL;
    std::ostringstream o2;
    o2 << big << ' ' << neg << ' ' << std::hex << big;
    std::printf("%s %s %s\n", o2.str().c_str(), std::to_string(big).c_str(), std::to_string(neg).c_str());
    std::istringstream in("-77 99");
    long long r1 = 0;
    unsigned long long r2 = 0;
    in >> r1 >> r2;
    std::printf("%lld %llu %d %d\n", r1, r2, (int)std::is_integral<long long>::value,
                (int)std::is_unsigned<std::make_unsigned<long long>::type>::value);
    // -2LL is a long long too (Browser/Layout.cpp: std::max(-2000000000LL, std::min(2000000000LL, v)))
    const long long lv = 7;
    std::printf("%s %s %d\n", F(-1LL), F(~1ULL), (int)std::max(-2000000000LL, std::min(2000000000LL, lv)));
    return 0;
}
