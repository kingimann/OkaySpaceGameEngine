void *memcpy(void *dst, void *src, unsigned int n) {
    unsigned char *d;
    unsigned char *s;
    unsigned int i;
    d = dst;
    s = src;
    for (i = 0; i < n; i = i + 1) d[i] = s[i];
    return dst;
}

void *memset(void *dst, int value, unsigned int n) {
    unsigned char *d;
    unsigned int i;
    d = dst;
    for (i = 0; i < n; i = i + 1) d[i] = value;
    return dst;
}

/* memchr (ISO/IEC 9899 7.24.5.1): the first of the n bytes at s equal to c (as unsigned char), or null. */
void *memchr(void *s, int c, unsigned long long n) {
    unsigned char *p;
    unsigned long long i;
    p = s;
    for (i = 0; i < n; i = i + 1) {
        if (p[i] == (unsigned char)c) return p + i;
    }
    return 0;
}

unsigned int strlen(char *s) {
    unsigned int n;
    n = 0;
    while (s[n] != 0) n = n + 1;
    return n;
}

/* wcslen (ISO/IEC 9899 7.29.4.6.1): the number of wide characters before the terminating zero; 16-bit units, as
   wchar_t is on Windows (Round 32). */
unsigned long long wcslen(unsigned short *s) {
    unsigned long long n;
    n = 0;
    while (s[n] != 0) n = n + 1;
    return n;
}

char *strcpy(char *dst, char *src) {
    unsigned int i;
    i = 0;
    while (src[i] != 0) {
        dst[i] = src[i];
        i = i + 1;
    }
    dst[i] = 0;
    return dst;
}

char *strcat(char *dst, char *src) {
    unsigned int n;
    n = strlen(dst);
    strcpy(dst + n, src);
    return dst;
}

/* ISO/IEC 9899 7.22.1.2: atoi is strtol(s, NULL, 10) as an int, and 7.22.1.4 has strtol skip leading white space (the
   isspace characters) and take one sign, + or - (Round 45: before, " 77" and "+5" read as 0). */
int atoi(char *s) {
    int n;
    int sign;
    unsigned int i;
    n = 0;
    sign = 1;
    i = 0;
    while (s[i] == ' ' || (s[i] >= 9 && s[i] <= 13)) i = i + 1;
    if (s[i] == '-') {
        sign = -1;
        i = i + 1;
    } else if (s[i] == '+') {
        i = i + 1;
    }
    while (s[i] >= '0' && s[i] <= '9') {
        n = n * 10 + (s[i] - '0');
        i = i + 1;
    }
    return n * sign;
}

int strcmp(char *a, char *b) {
    unsigned int i;
    i = 0;
    while (a[i] != 0 && b[i] != 0) {
        if (a[i] != b[i]) break;
        i = i + 1;
    }
    return a[i] - b[i];
}

void *memmove(void *dst, void *src, unsigned int n) {
    unsigned char *d;
    unsigned char *s;
    unsigned int i;
    d = dst;
    s = src;
    if (d <= s || d >= s + n) {
        for (i = 0; i < n; i = i + 1) d[i] = s[i];
    } else {
        i = n;
        while (i > 0) {
            i = i - 1;
            d[i] = s[i];
        }
    }
    return dst;
}

int memcmp(void *a, void *b, unsigned int n) {
    unsigned char *x;
    unsigned char *y;
    unsigned int i;
    x = a;
    y = b;
    for (i = 0; i < n; i = i + 1) {
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    }
    return 0;
}

int strncmp(char *a, char *b, unsigned int n) {
    unsigned int i;
    for (i = 0; i < n; i = i + 1) {
        unsigned char x;
        unsigned char y;
        x = a[i];
        y = b[i];
        if (x != y) return x < y ? -1 : 1;
        if (x == 0) return 0;
    }
    return 0;
}

char *strchr(char *s, int c) {
    unsigned int i;
    i = 0;
    for (;;) {
        if (s[i] == (char)c) return s + i;
        if (s[i] == 0) return 0;
        i = i + 1;
    }
}

/* Number conversions, written from the numeric string rules of ISO/IEC 9899 7.22.1: leading white space, an optional
 * sign, then digits (a base prefix 0x for base 16, and 0 or 0x when the base is 0); a decimal floating number is
 * digits, an optional fraction and an optional exponent. The floating value is built from the digits and scaled by
 * powers of ten, so it is not always the nearest double (the last digit or two can differ). */
static int is_space_char(int c) { return c == 32 || (c >= 9 && c <= 13); }

static int digit_of(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}

/* The 64-bit conversions (Round 31, for std::stoll and std::stoi); strtoul and strtol are these cut to 32 bits. */
unsigned long long strtoull(char *s, char **end, int base) {
    unsigned long long value;
    int neg;
    int d;
    char *p;
    char *start;
    value = 0;
    neg = 0;
    p = s;
    while (is_space_char(p[0])) p = p + 1;
    if (p[0] == '-') {
        neg = 1;
        p = p + 1;
    } else if (p[0] == '+') {
        p = p + 1;
    }
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p = p + 2;
        base = 16;
    } else if (base == 0 && p[0] == '0') {
        base = 8;
    } else if (base == 0) {
        base = 10;
    }
    start = p;
    while ((d = digit_of(p[0])) < base) {
        value = value * base + d;
        p = p + 1;
    }
    if (p == start && end != 0) {
        *end = s;
        return 0;
    }
    if (end != 0) *end = p;
    return neg ? 0 - value : value;
}

long long strtoll(char *s, char **end, int base) { return (long long)strtoull(s, end, base); }

unsigned long strtoul(char *s, char **end, int base) { return (unsigned long)strtoull(s, end, base); }

long strtol(char *s, char **end, int base) { return (long)strtoull(s, end, base); }

/* atol and atoll (ISO/IEC 9899 7.22.1.2: strtol and strtoll with base 10; Round 45, Platform/Messages.hpp's atol was
   declared by <cstdlib> but missing here). long is 32 bits on Windows x64. */
long atol(char *s) { return strtol(s, 0, 10); }
long long atoll(char *s) { return strtoll(s, 0, 10); }

/* strtod (ISO/IEC 9899 7.22.1.3), correctly rounded (Round 39; before, the digits were summed in double arithmetic and
   scaled by repeated multiplication, so a 16-digit decimal such as 999999999999999.9 came out one unit off and every
   subnormal became zero). Written from the IEEE 754 binary64 format (53-bit significand, round to nearest, ties to even,
   subnormals at 2^-1074): the decimal is the integer D of its first 800 significant digits times 10^E (a later digit
   that is not zero is a sticky bit), and D * 2^s / 10^-E (or D * 10^E / 2^-s) is worked out with integers of 32-bit
   limbs to 57 or 58 bits plus a sticky bit, then rounded once. Not read: hexadecimal, "inf", "nan". */
#define OKAY_BN_LIMBS 160
#define OKAY_MAX_DIGITS 800
/* (__okay_bn_mul_add and __okay_bn_shl are shared with printf.c's float formatting, Round 40.) */
void __okay_bn_mul_add(unsigned int *a, int *n, unsigned int m, unsigned int add) {
    unsigned long long carry;
    int i;
    carry = add;
    for (i = 0; i < *n; i = i + 1) {
        carry = carry + (unsigned long long)a[i] * m;
        a[i] = (unsigned int)carry;
        carry = carry >> 32;
    }
    if (carry != 0 && *n < OKAY_BN_LIMBS) {
        a[*n] = (unsigned int)carry;
        *n = *n + 1;
    }
}
void __okay_bn_shl(unsigned int *a, int *n, int bits) {
    int words;
    int b;
    int i;
    if (bits <= 0 || *n == 0) return;
    words = bits / 32;
    b = bits % 32;
    if (b != 0) {
        unsigned int top;
        top = a[*n - 1] >> (32 - b);
        for (i = *n - 1; i > 0; i = i - 1) a[i] = (a[i] << b) | (a[i - 1] >> (32 - b));
        a[0] = a[0] << b;
        if (top != 0 && *n < OKAY_BN_LIMBS) {
            a[*n] = top;
            *n = *n + 1;
        }
    }
    if (words > 0) {
        if (*n + words > OKAY_BN_LIMBS) words = OKAY_BN_LIMBS - *n;
        for (i = *n - 1; i >= 0; i = i - 1) a[i + words] = a[i];
        for (i = 0; i < words; i = i + 1) a[i] = 0;
        *n = *n + words;
    }
}
static int bn_bits(unsigned int *a, int n) {
    unsigned int top;
    int bits;
    while (n > 0 && a[n - 1] == 0) n = n - 1;
    if (n == 0) return 0;
    top = a[n - 1];
    bits = (n - 1) * 32;
    while (top != 0) {
        bits = bits + 1;
        top = top >> 1;
    }
    return bits;
}
static int bn_cmp(unsigned int *a, int na, unsigned int *b, int nb) {
    int i;
    while (na > 0 && a[na - 1] == 0) na = na - 1;
    while (nb > 0 && b[nb - 1] == 0) nb = nb - 1;
    if (na != nb) return na < nb ? -1 : 1;
    for (i = na - 1; i >= 0; i = i - 1) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    return 0;
}
static void bn_sub(unsigned int *a, int na, unsigned int *b, int nb) { /* a -= b, a >= b */
    unsigned long long borrow;
    int i;
    borrow = 0;
    for (i = 0; i < na; i = i + 1) {
        unsigned long long x;
        unsigned long long y;
        x = a[i];
        y = (i < nb ? (unsigned long long)b[i] : 0) + borrow;
        if (x >= y) {
            a[i] = (unsigned int)(x - y);
            borrow = 0;
        } else {
            a[i] = (unsigned int)(x + 4294967296ull - y);
            borrow = 1;
        }
    }
}
double strtod(char *s, char **end) {
    unsigned int num[OKAY_BN_LIMBS];
    unsigned int den[OKAY_BN_LIMBS];
    unsigned int t[OKAY_BN_LIMBS];
    int nn;
    int nd;
    int nt;
    int neg;
    int any;
    int kept;
    int sticky;
    int dexp;
    int shift;
    int bit;
    int i;
    int nb;
    int e2;
    unsigned long long q;
    unsigned long long mant;
    unsigned long long bits;
    double result;
    char *p;
    nn = 0;
    neg = 0;
    any = 0;
    kept = 0;
    sticky = 0;
    dexp = 0;
    p = s;
    while (is_space_char(p[0])) p = p + 1;
    if (p[0] == '-') {
        neg = 1;
        p = p + 1;
    } else if (p[0] == '+') {
        p = p + 1;
    }
    while (p[0] >= '0' && p[0] <= '9') {
        any = 1;
        if (kept > 0 || p[0] != '0') {
            if (kept < OKAY_MAX_DIGITS) {
                __okay_bn_mul_add(num, &nn, 10, (unsigned int)(p[0] - '0'));
                kept = kept + 1;
            } else {
                if (p[0] != '0') sticky = 1;
                if (dexp < 100000) dexp = dexp + 1;
            }
        }
        p = p + 1;
    }
    if (p[0] == '.') {
        p = p + 1;
        while (p[0] >= '0' && p[0] <= '9') {
            any = 1;
            if (kept > 0 || p[0] != '0') {
                if (kept < OKAY_MAX_DIGITS) {
                    __okay_bn_mul_add(num, &nn, 10, (unsigned int)(p[0] - '0'));
                    kept = kept + 1;
                    if (dexp > -100000) dexp = dexp - 1;
                } else if (p[0] != '0') {
                    sticky = 1;
                }
            } else if (dexp > -100000) {
                dexp = dexp - 1; /* a leading zero after the point */
            }
            p = p + 1;
        }
    }
    if (!any) {
        if (end != 0) *end = s;
        return 0.0;
    }
    if (p[0] == 'e' || p[0] == 'E') {
        char *x;
        int eneg;
        int ev;
        x = p + 1;
        eneg = 0;
        ev = 0;
        if (x[0] == '-') {
            eneg = 1;
            x = x + 1;
        } else if (x[0] == '+') {
            x = x + 1;
        }
        if (x[0] >= '0' && x[0] <= '9') {
            while (x[0] >= '0' && x[0] <= '9') {
                if (ev < 100000) ev = ev * 10 + (x[0] - '0');
                x = x + 1;
            }
            dexp = dexp + (eneg ? 0 - ev : ev);
            p = x;
        }
    }
    if (end != 0) *end = p;
    if (kept == 0 || bn_bits(num, nn) == 0) return neg ? -0.0 : 0.0;
    if (kept + dexp > 310) {
        bits = 0x7FF0000000000000ull; /* above the largest double: infinity */
        if (neg) bits = bits | 0x8000000000000000ull;
        memcpy(&result, &bits, 8);
        return result;
    }
    if (kept + dexp < -330) return neg ? -0.0 : 0.0; /* below half the smallest subnormal */
    /* den = 10^-dexp (or 1) */
    den[0] = 1;
    nd = 1;
    for (i = 0; i < 0 - dexp; i = i + 1) __okay_bn_mul_add(den, &nd, 10, 0);
    for (i = 0; i < dexp; i = i + 1) __okay_bn_mul_add(num, &nn, 10, 0);
    /* num * 2^shift / den in [2^56, 2^58) */
    shift = 57 - (bn_bits(num, nn) - bn_bits(den, nd));
    if (shift > 0) __okay_bn_shl(num, &nn, shift);
    else __okay_bn_shl(den, &nd, 0 - shift);
    q = 0;
    for (bit = 58; bit >= 0; bit = bit - 1) {
        nt = nd;
        for (i = 0; i < nd; i = i + 1) t[i] = den[i];
        __okay_bn_shl(t, &nt, bit);
        if (bn_cmp(num, nn, t, nt) >= 0) {
            bn_sub(num, nn, t, nt);
            q = q | (1ull << bit);
        }
    }
    if (bn_bits(num, nn) != 0) sticky = 1;
    /* q * 2^-shift: keep 54 bits (53 and a guard bit) */
    nb = 0;
    for (mant = q; mant != 0; mant = mant >> 1) nb = nb + 1;
    e2 = 0 - shift;
    while (nb > 54) {
        if (q & 1) sticky = 1;
        q = q >> 1;
        nb = nb - 1;
        e2 = e2 + 1;
    }
    /* the significand's last bit weighs 2^(e2 + 1); a subnormal's weighs 2^-1074 */
    while (e2 + 1 < -1074) {
        if (q & 1) sticky = 1;
        q = q >> 1;
        e2 = e2 + 1;
    }
    mant = q >> 1;
    if ((q & 1) && (sticky || (mant & 1))) mant = mant + 1; /* to nearest, ties to even */
    if (mant == (1ull << 53)) {
        mant = mant >> 1;
        e2 = e2 + 1;
    }
    if (mant < (1ull << 52)) {
        bits = mant; /* a subnormal (or zero): biased exponent 0 */
    } else {
        int be;
        be = e2 + 1 + 52 + 1023;
        if (be >= 2047) bits = 0x7FF0000000000000ull;
        else bits = ((unsigned long long)be << 52) | (mant & 0xFFFFFFFFFFFFFull);
    }
    if (neg) bits = bits | 0x8000000000000000ull;
    memcpy(&result, &bits, 8);
    return result;
}

float strtof(char *s, char **end) { return (float)strtod(s, end); }

double atof(char *s) { return strtod(s, 0); }
