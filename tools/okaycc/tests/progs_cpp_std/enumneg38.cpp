// unnamed enumerations with negative values ([dcl.enum] p5, p7) and the types of octal and
// hexadecimal literals ([lex.icon] p3)
#include <cstdio>
enum { kNeg = -1, kPos = 5 };
enum { kBig = -3000000000LL };
enum { kLow = -2147483647 - 1, kHigh = 7 };
static const char *T(int) { return "int"; }
static const char *T(unsigned) { return "unsigned"; }
static const char *T(long) { return "long"; }
static const char *T(unsigned long) { return "unsigned long"; }
static const char *T(long long) { return "long long"; }
static const char *T(unsigned long long) { return "unsigned long long"; }
struct S { enum { kM = -4 }; int v = kM; };
int main() {
    auto x = kNeg;
    long long y = kNeg;
    std::printf("%d %lld %d %d %s %s\n", (int)sizeof(kNeg), y, kNeg < 0 ? 1 : 0, (int)sizeof(kBig), T(kNeg), T(kBig));
    int v = kNeg + kPos;
    std::printf("%d %d %d %d\n", v, x == -1, kLow < kHigh, kNeg * 3);
    long w = kNeg;
    unsigned long z = (unsigned long)kNeg;
    std::printf("%ld %lu %d %d\n", w, z, S().v, S::kM / 2);
    std::printf("%s %s %s %s\n", T(0xFFFFFFFF), T(0x7FFFFFFF), T(0x100000000), T(037777777777));
    std::printf("%s %s %s %s\n", T(4294967295), T(0xFFFFFFFFFFFFFFFF), T(0x8000000000000000L), T(0xFFFFFFFFFFFFFFFFLL));
    std::printf("%s %s %s\n", T(0x80000000u), T(0x7FFFFFFFFFFFFFFF), T(0x80000000L));
    auto h = 0xFFFFFFFF;
    long long nx = -0x80000000;
    long long nd = -2147483648;
    std::printf("%d %lld %lld %d\n", (int)sizeof(h), nx, nd, (int)(0xFFFFFFFF > 0));
    std::printf("%d %d\n", (int)(-1 < 0xFFFFFFFF), (int)(-1 < 0x7FFFFFFF));
    unsigned u = 0x80000000 >> 4;
    int sh = (int)(0xF0000000 >> 28);
    std::printf("%u %d\n", u, sh);
    return 0;
}
