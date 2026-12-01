// strtod reads the correctly rounded double (ISO C 7.22.1.3 p5, IEEE 754 round to nearest, ties to even), hexadecimal
// floating input (0x1.8p3) and sets errno to ERANGE on overflow and on an inexact result below the smallest normal
// number, as glibc does. Round 43: before, 1e308 came out one unit in the last place high, 0x1p3 was read as 0 and
// errno was never set (a JSON reader accepted the number 1e999). The random part draws 4000 decimal strings of up to 25
// digits with exponents over the whole range from a fixed linear congruential sequence and prints every result's bits.
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static unsigned long long state = 88172645463325252ull;
static unsigned next(unsigned n) {
    state = state * 6364136223846793005ull + 1442695040888963407ull;
    return (unsigned)((state >> 33) % n);
}
static void one(const char *s) {
    char *e;
    errno = 0;
    double d = std::strtod(s, &e);
    unsigned long long bits;
    std::memcpy(&bits, &d, 8);
    std::printf("%s %016llx %d %d\n", s, bits, errno == ERANGE ? 1 : 0, (int)(e - s));
}
int main() {
    const char *fixed[] = {"1e999", "-1e999", "1e-999", "1e308", "1.7976931348623157e308", "1.7976931348623158e308",
                           "1.7976931348623159e308", "2e308", "4.9e-324", "2.4703282292062327e-324",
                           "2.4703282292062328e-324", "1e-320", "2.2250738585072011e-308", "2.2250738585072014e-308",
                           "0x1p3", "0x1.8p1", "-0X.8P-2", "0x1p-1074", "0x1p-1075", "0x1.0000000000001p0",
                           "0x1.00000000000008p0", "0x1.00000000000018p0", "0x1fffffffffffffp971", "0x1p1024", "0x",
                           "0x.p1", "9007199254740993", "9007199254740995", "0.1", "0.30000000000000004", "123456789012345678901234567890",
                           "1e23", "8.98846567431158e307", "  12.5e+2xyz", "1e", ".5", "-0", "0e-99999", "00000.000001e6",
                           "3.14159265358979323846264338327950288419716939937510582097494459"};
    for (const char *s : fixed) one(s);
    char buf[64];
    for (int k = 0; k < 4000; ++k) {
        int n = 1 + (int)next(25);
        int p = 0;
        if (next(4) == 0) buf[p++] = '-';
        int point = (int)next((unsigned)n + 1);
        for (int i = 0; i < n; ++i) {
            if (i == point) buf[p++] = '.';
            buf[p++] = (char)('0' + next(10));
        }
        std::sprintf(buf + p, "e%d", (int)next(700) - 350);
        one(buf);
    }
    return 0;
}
