int write(int fd, char *buf, int n);
char *strcpy(char *dst, char *src) {
    int i;
    i = 0;
    while (src[i] != 0) {
        dst[i] = src[i];
        i = i + 1;
    }
    dst[i] = 0;
    return dst;
}
char *strcat(char *dst, char *src) {
    int i;
    int j;
    i = 0;
    while (dst[i] != 0) i = i + 1;
    j = 0;
    while (src[j] != 0) {
        dst[i] = src[j];
        i = i + 1;
        j = j + 1;
    }
    dst[i] = 0;
    return dst;
}
int atoi(char *s) {
    int i;
    int n;
    int neg;
    i = 0;
    n = 0;
    neg = 0;
    while (s[i] == ' ' || (s[i] >= 9 && s[i] <= 13)) i = i + 1; /* as strtol (7.22.1.2): any white space, a sign */
    if (s[i] == '-' || s[i] == '+') {
        neg = s[i] == '-';
        i = i + 1;
    }
    while (s[i] >= '0' && s[i] <= '9') {
        n = n * 10 + (s[i] - '0');
        i = i + 1;
    }
    if (neg) n = -n;
    return n;
}
int puts(char *s) {
    int n;
    int i;
    n = 0;
    i = 0;
    while (s[i] != 0) {
        char b;
        b = s[i];
        if (write(1, &b, 1) != 1) return -1;
        n = n + 1;
        i = i + 1;
    }
    if (write(1, "\n", 1) != 1) return -1;
    return n + 1;
}
/* strtoul and strtol (ISO C 7.22.1.4): leading white space, an optional sign, then digits in base 2
 * to 36 (base 0: 0x for 16, a leading 0 for 8, else 10; base 16 also takes 0x). An out-of-range value
 * gives ULONG_MAX, LONG_MAX or LONG_MIN (errno is not set: there is no errno yet). *end is the first
 * character not used, or s when there is no number. */
static int digitOf(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}
static unsigned long scanInt(char *s, char **end, int base, int *neg, int *over) {
    int i;
    unsigned long v;
    int any;
    unsigned long limit;
    i = 0;
    v = 0;
    any = 0;
    *neg = 0;
    *over = 0;
    while (s[i] == ' ' || (s[i] >= 9 && s[i] <= 13)) i = i + 1;
    if (s[i] == '-' || s[i] == '+') {
        *neg = s[i] == '-';
        i = i + 1;
    }
    if ((base == 0 || base == 16) && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X') && digitOf(s[i + 2]) < 16) {
        base = 16;
        i = i + 2;
    } else if (base == 0 && s[i] == '0') {
        base = 8;
    } else if (base == 0) {
        base = 10;
    }
    limit = (unsigned long)-1 / (unsigned long)base;
    while (digitOf(s[i]) < base) {
        unsigned long d;
        d = (unsigned long)digitOf(s[i]);
        if (v > limit || (v == limit && d > (unsigned long)-1 % (unsigned long)base)) *over = 1;
        else v = v * (unsigned long)base + d;
        any = 1;
        i = i + 1;
    }
    if (end) *end = any ? s + i : s;
    return v;
}
unsigned long strtoul(char *s, char **end, int base) {
    int neg;
    int over;
    unsigned long v;
    v = scanInt(s, end, base, &neg, &over);
    if (over) return (unsigned long)-1;
    return neg ? (unsigned long)0 - v : v;
}
long strtol(char *s, char **end, int base) {
    int neg;
    int over;
    unsigned long v;
    unsigned long lim;
    v = scanInt(s, end, base, &neg, &over);
    lim = neg ? (unsigned long)1 << 63 : ((unsigned long)1 << 63) - 1;
    if (over || v > lim) return neg ? (long)((unsigned long)1 << 63) : (long)lim;
    return neg ? (long)((unsigned long)0 - v) : (long)v;
}
long long strtoll(char *s, char **end, int base) { return strtol(s, end, base); }
unsigned long long strtoull(char *s, char **end, int base) { return strtoul(s, end, base); }
long atol(char *s) { return strtol(s, 0, 10); }
long long atoll(char *s) { return strtol(s, 0, 10); }
/* strtod, strtof and atof (ISO C 7.22.1.3, 7.22.1.2): leading white space, a sign, then decimal digits
 * with an optional point and exponent, hexadecimal digits after "0x" with an optional point and a binary
 * exponent "p" (ISO C 6.4.4.2), or "inf", "infinity" or "nan" (any case). Our own code (Round 43; before, the
 * result could be one unit in the last place off, 1e308 among them, hexadecimal input was not read and errno
 * was not set). The digits make an integer D (at most BIG_DIGITS of them; a nonzero digit after those only
 * marks the value inexact) and the value is D * 10^e * 2^f, an exact fraction P / Q of big integers. The
 * quotient is taken with 54 or 55 significant bits (53 for the double, one to round with) and a sticky bit
 * for the remainder, then rounded to nearest, ties to even (IEEE 754 roundTiesToEven). Below 2^-1022 fewer
 * bits are kept (subnormals). errno is ERANGE when the result overflows to an infinity, or is below the
 * smallest normal number and not exact (ISO C 7.22.1.3 p10; glibc does the same). */
#define BIG_LIMBS 300
#define BIG_DIGITS 780
typedef struct {
    int n;                       /* limbs in use, least significant first */
    unsigned int d[BIG_LIMBS];
} Big;
static void bigSet(Big *a, unsigned long v) {
    a->n = 0;
    while (v != 0) {
        a->d[a->n] = (unsigned int)v;
        a->n = a->n + 1;
        v = v >> 32;
    }
}
static void bigMulAdd(Big *a, unsigned int mul, unsigned int add) {
    int i;
    unsigned long carry;
    carry = add;
    for (i = 0; i < a->n; i = i + 1) {
        unsigned long t;
        t = (unsigned long)a->d[i] * mul + carry;
        a->d[i] = (unsigned int)t;
        carry = t >> 32;
    }
    if (carry != 0 && a->n < BIG_LIMBS) {
        a->d[a->n] = (unsigned int)carry;
        a->n = a->n + 1;
    }
}
static void bigPow10(Big *a, int k) {
    while (k >= 9) {
        bigMulAdd(a, 1000000000u, 0);
        k = k - 9;
    }
    while (k > 0) {
        bigMulAdd(a, 10u, 0);
        k = k - 1;
    }
}
static void bigShl(Big *a, int k) {
    int w;
    int b;
    int i;
    if (a->n == 0 || k <= 0) return;
    w = k / 32;
    b = k % 32;
    if (b != 0) {
        unsigned int top;
        top = a->d[a->n - 1] >> (32 - b);
        for (i = a->n - 1; i > 0; i = i - 1) a->d[i] = (a->d[i] << b) | (a->d[i - 1] >> (32 - b));
        a->d[0] = a->d[0] << b;
        if (top != 0) {
            a->d[a->n] = top;
            a->n = a->n + 1;
        }
    }
    if (w > 0) {
        for (i = a->n - 1; i >= 0; i = i - 1) a->d[i + w] = a->d[i];
        for (i = 0; i < w; i = i + 1) a->d[i] = 0;
        a->n = a->n + w;
    }
}
static int bigBits(Big *a) {
    unsigned int top;
    int b;
    if (a->n == 0) return 0;
    top = a->d[a->n - 1];
    b = 0;
    while (top != 0) {
        b = b + 1;
        top = top >> 1;
    }
    return (a->n - 1) * 32 + b;
}
/* Limb i of b shifted left by k bits. */
static unsigned int bigLimbShifted(Big *b, int i, int k) {
    int w;
    int s;
    unsigned int lo;
    unsigned int hi;
    w = k / 32;
    s = k % 32;
    hi = (i - w >= 0 && i - w < b->n) ? b->d[i - w] : 0;
    if (s == 0) return hi;
    lo = (i - w - 1 >= 0 && i - w - 1 < b->n) ? b->d[i - w - 1] : 0;
    return (hi << s) | (lo >> (32 - s));
}
/* a >= b * 2^k, then a -= b * 2^k when it is. */
static int bigSubShifted(Big *a, Big *b, int k) {
    int i;
    int top;
    unsigned long borrow;
    top = b->n + k / 32 + 1;
    if (a->n > top) top = a->n;
    for (i = top - 1; i >= 0; i = i - 1) {
        unsigned int x;
        unsigned int y;
        x = i < a->n ? a->d[i] : 0;
        y = bigLimbShifted(b, i, k);
        if (x != y) {
            if (x < y) return 0;
            break;
        }
    }
    borrow = 0;
    for (i = 0; i < a->n; i = i + 1) {
        unsigned long x;
        unsigned long y;
        x = a->d[i];
        y = (unsigned long)bigLimbShifted(b, i, k) + borrow;
        if (x >= y) {
            a->d[i] = (unsigned int)(x - y);
            borrow = 0;
        } else {
            a->d[i] = (unsigned int)(x + 4294967296ul - y);
            borrow = 1;
        }
    }
    while (a->n > 0 && a->d[a->n - 1] == 0) a->n = a->n - 1;
    return 1;
}
static int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int lowerIs(char *s, char *word) {
    int i;
    for (i = 0; word[i] != 0; i = i + 1) {
        char c;
        c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != word[i]) return 0;
    }
    return 1;
}
char *memcpy(char *dst, char *src, int n);
/* D * 10^e * 2^f rounded to a double; *range is set when it overflows or is tiny and inexact. */
static double bigToDouble(Big *num, int e, int f, int inexactDigits, int *range) {
    Big q;
    int b;
    int s;
    int k;
    int guard;
    int sticky;
    unsigned long m;
    unsigned long bits;
    int biased;
    double out;
    *range = 0;
    if (num->n == 0) return 0.0;
    /* far outside the double range: an infinity or zero at once (the big integers stay small) */
    if (e > 400 || f + 3 * e > 1400) {
        *range = 1;
        return 1.0 / 0.0;
    }
    if (e < -(BIG_DIGITS + 400) || f < -2400) {
        *range = 1;
        return 0.0;
    }
    bigSet(&q, 1);
    if (e >= 0) bigPow10(num, e);
    else bigPow10(&q, -e);
    if (f >= 0) bigShl(num, f);
    else bigShl(&q, -f);
    b = bigBits(num) - bigBits(&q);
    /* the quotient num * 2^s / q has 54 or 55 bits; at most 1075 fractional bits (2^-1074 and a guard bit) */
    s = 54 - b;
    if (s > 1075) s = 1075;
    if (s >= 0) bigShl(num, s);
    else bigShl(&q, -s);
    m = 0;
    for (k = 56; k >= 0; k = k - 1)
        if (bigSubShifted(num, &q, k)) m = m | ((unsigned long)1 << k);
    sticky = num->n != 0 || inexactDigits;
    while (m >= ((unsigned long)1 << 54)) {
        if (m & 1) sticky = 1;
        m = m >> 1;
        s = s - 1;
    }
    guard = (int)(m & 1);
    m = m >> 1;
    s = s - 1;
    if (guard && (sticky || (m & 1))) {
        m = m + 1;
        if (m == ((unsigned long)1 << 53)) {
            m = m >> 1;
            s = s - 1;
        }
    }
    if (m == 0) {
        *range = 1;
        return 0.0;
    }
    if (m < ((unsigned long)1 << 52)) {
        /* a subnormal: s is 1074 here, the value m * 2^-1074 */
        if (guard || sticky) *range = 1;
        bits = m;
    } else {
        biased = 52 - s + 1023;
        if (biased >= 2047) {
            *range = 1;
            return 1.0 / 0.0;
        }
        bits = ((unsigned long)biased << 52) | (m & (((unsigned long)1 << 52) - 1));
    }
    memcpy((char *)&out, (char *)&bits, 8);
    return out;
}
double strtod(char *s, char **end) {
    int i;
    int neg;
    int any;
    int digits;
    int e;
    int f;
    int ex;
    int exNeg;
    int j;
    int lost;
    int range;
    int hex;
    Big num;
    double v;
    i = 0;
    while (s[i] == ' ' || (s[i] >= 9 && s[i] <= 13)) i = i + 1;
    neg = 0;
    if (s[i] == '-' || s[i] == '+') {
        neg = s[i] == '-';
        i = i + 1;
    }
    if (lowerIs(s + i, "inf")) {
        i = i + (lowerIs(s + i, "infinity") ? 8 : 3);
        if (end) *end = s + i;
        v = 1.0 / 0.0;
        return neg ? -v : v;
    }
    if (lowerIs(s + i, "nan")) {
        if (end) *end = s + i + 3;
        v = 0.0 / 0.0;
        return neg ? v : -v;
    }
    hex = s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X') &&
          (hexValue(s[i + 2]) >= 0 || (s[i + 2] == '.' && hexValue(s[i + 3]) >= 0));
    bigSet(&num, 0);
    any = 0;
    digits = 0;
    lost = 0;
    e = 0;
    f = 0;
    if (hex) {
        i = i + 2;
        while (hexValue(s[i]) >= 0) {
            any = 1;
            if (digits < BIG_DIGITS) {
                bigMulAdd(&num, 16u, (unsigned int)hexValue(s[i]));
                if (num.n != 0) digits = digits + 1;
            } else {
                f = f + 4;
                if (s[i] != '0') lost = 1;
            }
            i = i + 1;
        }
        if (s[i] == '.') {
            i = i + 1;
            while (hexValue(s[i]) >= 0) {
                any = 1;
                if (digits < BIG_DIGITS) {
                    bigMulAdd(&num, 16u, (unsigned int)hexValue(s[i]));
                    if (num.n != 0) digits = digits + 1;
                    f = f - 4;
                } else if (s[i] != '0') {
                    lost = 1;
                }
                i = i + 1;
            }
        }
    } else {
        while (s[i] >= '0' && s[i] <= '9') {
            any = 1;
            if (digits < BIG_DIGITS) {
                bigMulAdd(&num, 10u, (unsigned int)(s[i] - '0'));
                if (num.n != 0) digits = digits + 1;
            } else {
                e = e + 1;
                if (s[i] != '0') lost = 1;
            }
            i = i + 1;
        }
        if (s[i] == '.') {
            i = i + 1;
            while (s[i] >= '0' && s[i] <= '9') {
                any = 1;
                if (digits < BIG_DIGITS) {
                    bigMulAdd(&num, 10u, (unsigned int)(s[i] - '0'));
                    if (num.n != 0) digits = digits + 1;
                    e = e - 1;
                } else if (s[i] != '0') {
                    lost = 1;
                }
                i = i + 1;
            }
        }
    }
    if (!any) {
        if (end) *end = s;
        return 0.0;
    }
    if ((!hex && (s[i] == 'e' || s[i] == 'E')) || (hex && (s[i] == 'p' || s[i] == 'P'))) {
        j = i + 1;
        exNeg = 0;
        if (s[j] == '-' || s[j] == '+') {
            exNeg = s[j] == '-';
            j = j + 1;
        }
        if (s[j] >= '0' && s[j] <= '9') {
            ex = 0;
            while (s[j] >= '0' && s[j] <= '9') {
                if (ex < 100000) ex = ex * 10 + (s[j] - '0');
                j = j + 1;
            }
            if (hex) f = exNeg ? f - ex : f + ex;
            else e = exNeg ? e - ex : e + ex;
            i = j;
        }
    }
    if (end) *end = s + i;
    v = bigToDouble(&num, e, f, lost, &range);
    if (range) *__okay_errno() = 34;  /* ERANGE */
    return neg ? -v : v;
}
float strtof(char *s, char **end) { return (float)strtod(s, end); }
double atof(char *s) { return strtod(s, 0); }
/* getenv (ISO C 7.22.4.6). Our program start does not keep envp, so the environment is read once
 * from /proc/self/environ (Linux proc(5): NAME=value strings, each ended by a zero byte) with the
 * system calls open 2, read 0 and close 3, into a fixed buffer. */
#include <__okay_sysnum.h>
#ifdef __aarch64__
/* the generic system call table has no open: openat with AT_FDCWD (-100) and one more argument */
long syscall(long n, long a, long b, long c, long d);
#define ENV_OPEN() syscall(__NR_openat, -100, (long)"/proc/self/environ", 0, 0)
#define ENV_READ(fd, p, n) syscall(__NR_read, fd, p, n, 0)
#define ENV_CLOSE(fd) syscall(__NR_close, fd, 0, 0, 0)
#else
long syscall(long n, long a, long b, long c);
#define ENV_OPEN() syscall(__NR_open, (long)"/proc/self/environ", 0, 0)
#define ENV_READ(fd, p, n) syscall(__NR_read, fd, p, n)
#define ENV_CLOSE(fd) syscall(__NR_close, fd, 0, 0)
#endif
static char gEnv[65536];
static int gEnvLen = -1;
static void envLoad(void) {
    long fd;
    long r;
    if (gEnvLen < 0) {
        gEnvLen = 0;
        fd = ENV_OPEN();
        if (fd >= 0) {
            for (;;) {
                if (gEnvLen >= 65535) break;
                r = ENV_READ(fd, (long)(gEnv + gEnvLen), (long)(65535 - gEnvLen));
                if (r <= 0) break;
                gEnvLen = gEnvLen + (int)r;
            }
            ENV_CLOSE(fd);
        }
        gEnv[gEnvLen] = 0;
    }
}
char *getenv(char *name) {
    int i;
    int k;
    envLoad();
    i = 0;
    while (i < gEnvLen) {
        k = 0;
        while (name[k] != 0 && gEnv[i + k] == name[k]) k = k + 1;
        if (name[k] == 0 && gEnv[i + k] == '=') return gEnv + i + k + 1;
        while (i < gEnvLen && gEnv[i] != 0) i = i + 1;
        i = i + 1;
    }
    return 0;
}

/* setenv and unsetenv (POSIX <stdlib.h>): change the copy of the environment getenv reads (the
 * buffer above). A name that is empty or holds '=' is EINVAL (22); no room is ENOMEM (12). The
 * process's own environment block (what a child process would get) is not changed. */
int *__okay_errno(void);
int unsetenv(char *name) {
    int i;
    int k;
    int n;
    int len;
    if (!name || !name[0]) { *__okay_errno() = 22; return -1; }
    for (k = 0; name[k]; k = k + 1)
        if (name[k] == '=') { *__okay_errno() = 22; return -1; }
    envLoad();
    i = 0;
    while (i < gEnvLen) {
        len = 0;
        while (i + len < gEnvLen && gEnv[i + len] != 0) len = len + 1;
        k = 0;
        while (name[k] != 0 && gEnv[i + k] == name[k]) k = k + 1;
        if (name[k] == 0 && gEnv[i + k] == '=') {
            for (n = i; n + len + 1 <= gEnvLen; n = n + 1) gEnv[n] = gEnv[n + len + 1];
            gEnvLen = gEnvLen - (len + 1);
            continue;
        }
        i = i + len + 1;
    }
    return 0;
}
int setenv(char *name, char *value, int overwrite) {
    int k;
    int v;
    if (!name || !name[0]) { *__okay_errno() = 22; return -1; }
    for (k = 0; name[k]; k = k + 1)
        if (name[k] == '=') { *__okay_errno() = 22; return -1; }
    if (getenv(name) && !overwrite) return 0;
    unsetenv(name);
    v = 0;
    while (value && value[v]) v = v + 1;
    if (gEnvLen + k + v + 2 >= 65535) { *__okay_errno() = 12; return -1; }
    for (int q = 0; q < k; q = q + 1) gEnv[gEnvLen + q] = name[q];
    gEnv[gEnvLen + k] = '=';
    for (int q = 0; q < v; q = q + 1) gEnv[gEnvLen + k + 1 + q] = value[q];
    gEnv[gEnvLen + k + 1 + v] = 0;
    gEnvLen = gEnvLen + k + v + 2;
    gEnv[gEnvLen] = 0;
    return 0;
}

/* errno (ISO C 7.5): one int for the program (one thread). <cerrno> makes errno (*__okay_errno()). */
int __okay_errno_value;
int *__okay_errno(void) { return &__okay_errno_value; }

/* rand and srand (ISO C 7.22.2): the linear congruential generator of the example in ISO C 7.22.2.2
 * p5 (next = next * 1103515245 + 12345, the result bits 16 to 30), RAND_MAX 32767; seed 1 when srand
 * was not called. The sequence is not glibc's (the standard leaves it to the implementation). */
static unsigned long gRandNext = 1;
int rand(void) {
    gRandNext = gRandNext * 1103515245 + 12345; /* dup-allow: our libc for compiled programs, ISO C's example */
    return (int)((unsigned int)(gRandNext / 65536) % 32768);
}
void srand(unsigned int seed) { gRandNext = seed; }
