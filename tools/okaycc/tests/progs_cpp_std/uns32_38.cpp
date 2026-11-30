// unsigned int arithmetic is modulo 2^32 ([basic.fundamental] p2), so a result widened to a 64-bit
// type ([conv.integral] p2) is 0 .. 2^32 - 1: 1u - 2u as a long long is 4294967295, -0x80000000
// (an unsigned int, [lex.icon] p3) is 2147483648.
#include <cstdio>
static long long f(long long x) { return x; }
int main() {
    unsigned a = 1, b = 2;
    long long d = a - b;
    long e = a - b;
    unsigned long g = a - b;
    long long h = f(a - b);
    long long k = (a - b) + 0LL;
    unsigned c = a - b;
    long long m = c;
    std::printf("%lld %ld %lu %lld %lld %lld\n", d, e, g, h, k, m);
    unsigned x = 0x80000000;
    long long n1 = -x, n2 = -0x80000000, n3 = -(0x80000000u), n4 = 0 - 0x80000000;
    std::printf("%lld %lld %lld %lld\n", n1, n2, n3, n4);
    unsigned big = 0xFFFFFFF0u;
    long long s1 = big + 32u, s2 = big * 2u, s3 = ~a, s4 = a << 31 << 1;
    std::printf("%lld %lld %lld %lld\n", s1, s2, s3, s4);
    int i = -5;
    long long w1 = i * 3, w2 = -i - 10;
    unsigned short us = 65535;
    long long w3 = us + 1;
    std::printf("%lld %lld %lld %d\n", w1, w2, w3, (int)((a - b) > 0x7fffffffLL));
    unsigned u2 = 0xFFFFFFFFu, u3 = 0xFFFFFFFFu;
    long long inc = ++u2;
    long long cv = (u3 += 5u);
    unsigned u4 = 0;
    long long dec = u4--;
    long long dec2 = --u4;
    std::printf("%lld %lld %lld %lld\n", inc, cv, dec, dec2);
    return 0;
}
