/* printf and snprintf share one formatter.
 * Written from the fprintf conversion description in ISO/IEC 9899 (7.21.6.1):
 * flags - + space 0 #, a decimal width, an optional precision, and d i u x X c s f F e E g G.
 * The digits and the padding are worked out here. Round 40: a floating value is converted exactly (the binary64 value
 * as a big integer, IEEE 754), then rounded to the precision, half to even; before, %f truncated digit by digit
 * ("%.4f" of 0.12345 gave 0.1234, "%.0f" of 1.5 gave 1), read the whole part as an int (3000000000.0 printed
 * 18446744071562067968), and %e and %g were not there. snprintf returns the length the whole text has (7.21.6.5), not
 * only what fitted.
 */

typedef char *va_list;

__declspec(dllimport) void *GetStdHandle(unsigned int n);
__declspec(dllimport) int WriteFile(void *h, void *buf, unsigned int n, unsigned int *wrote, void *ov);


/* A big unsigned integer: little-endian 32-bit words, at most 160 (string.c's OKAY_BN_LIMBS; any binary64 value times
 * 10^340 fits). Multiplying and shifting left are string.c's (strtod uses them too). */
#define OKAY_BN 160
void __okay_bn_mul_add(unsigned int *a, int *n, unsigned int m, unsigned int add);
void __okay_bn_shl(unsigned int *a, int *n, int bits);

/* a >>= bits; *rest gets 0 when the bits shifted out were all zero, 1 when below half, 2 exactly half, 3 above. */
static void fbn_shr(unsigned int *a, int *n, int bits, int *rest) {
    int words;
    int k;
    int i;
    int half_bit;
    int any_below;
    int half;
    *rest = 0;
    if (bits <= 0) return;
    half = 0;
    any_below = 0;
    half_bit = bits - 1;
    for (i = 0; i < *n && i * 32 <= half_bit; i = i + 1) {
        unsigned int w;
        w = a[i];
        if ((i + 1) * 32 <= half_bit) {
            if (w != 0) any_below = 1;
        } else {
            int b;
            b = half_bit - i * 32;
            if ((w >> b) & 1u) half = 1;
            if (b > 0 && (w & ((1u << b) - 1u)) != 0) any_below = 1;
        }
    }
    *rest = half ? (any_below ? 3 : 2) : (any_below ? 1 : 0);
    words = bits / 32;
    k = bits % 32;
    if (words >= *n) {
        *n = 0;
        return;
    }
    for (i = 0; i + words < *n; i = i + 1) a[i] = a[i + words];
    *n = *n - words;
    if (k != 0) {
        for (i = 0; i < *n - 1; i = i + 1) a[i] = (a[i] >> k) | (a[i + 1] << (32 - k));
        a[*n - 1] = a[*n - 1] >> k;
    }
    while (*n > 0 && a[*n - 1] == 0) *n = *n - 1;
}

static unsigned int fbn_div_small(unsigned int *a, int *n, unsigned int d) {
    unsigned long long r;
    int i;
    r = 0;
    for (i = *n - 1; i >= 0; i = i - 1) {
        r = (r << 32) | a[i];
        a[i] = (unsigned int)(r / d);
        r = r % d;
    }
    while (*n > 0 && a[*n - 1] == 0) *n = *n - 1;
    return (unsigned int)r;
}

static void fbn_add_one(unsigned int *a, int *n) {
    int i;
    for (i = 0; i < *n; i = i + 1) {
        a[i] = a[i] + 1;
        if (a[i] != 0) return;
    }
    if (*n < OKAY_BN) {
        a[*n] = 1;
        *n = *n + 1;
    }
}

/* The decimal digits of m * 2^e * 10^s as an integer, rounded half to even (nearest 1) or down (nearest 0), into out
 * (no sign, no leading zeros, none at all for zero); returns their count. */
static int okay_scaled_digits(unsigned long long m, int e, int s, int nearest, char *out) {
    unsigned int a[OKAY_BN];
    int n;
    int rest;
    int k;
    int msd;
    int sticky;
    int up;
    int len;
    int i;
    char rev[700];
    n = 0;
    if (m != 0) {
        a[0] = (unsigned int)m;
        a[1] = (unsigned int)(m >> 32);
        n = a[1] != 0 ? 2 : 1;
    }
    if (e > 0) __okay_bn_shl(a, &n, e);
    for (i = 0; i < s; i = i + 1) __okay_bn_mul_add(a, &n, 10, 0);
    rest = 0;
    if (e < 0) fbn_shr(a, &n, -e, &rest);
    k = s < 0 ? -s : 0;
    msd = -1;
    sticky = 0;
    for (i = 0; i < k; i = i + 1) {
        int d;
        d = (int)fbn_div_small(a, &n, 10);
        if (msd > 0) sticky = 1;
        msd = d;
    }
    if (k > 0) {
        if (rest != 0) sticky = 1;
        if (msd > 5 || (msd == 5 && sticky)) up = 1;
        else if (msd == 5) up = 2; /* a tie */
        else up = 0;
    } else {
        up = rest == 3 ? 1 : rest == 2 ? 2 : 0;
    }
    if (up == 2) up = n > 0 && (a[0] & 1u) ? 1 : 0;
    if (!nearest) up = 0;
    if (up) fbn_add_one(a, &n);
    len = 0;
    while (n > 0) {
        unsigned int chunk;
        int j;
        chunk = fbn_div_small(a, &n, 1000000000u);
        for (j = 0; j < 9; j = j + 1) {
            rev[len] = (char)('0' + chunk % 10);
            len = len + 1;
            chunk = chunk / 10;
        }
    }
    while (len > 0 && rev[len - 1] == '0') len = len - 1;
    for (i = 0; i < len; i = i + 1) out[i] = rev[len - 1 - i];
    return len;
}

/* The decimal exponent x of a nonzero m * 2^e (10^x <= value < 10^(x+1)), and its first p significant digits rounded
 * half to even into digits (x moves up by one when the rounding carries into a new digit, 9.99 -> 10.0). */
static int okay_decimal_exponent(unsigned long long m, int e, int p, char *digits) {
    int bitlen;
    int x;
    int nd;
    int tries;
    double est;
    unsigned long long t;
    bitlen = 0;
    for (t = m; t != 0; t = t >> 1) bitlen = bitlen + 1;
    est = (double)(e + bitlen - 1) * 0.30102999566398119521;
    x = (int)est;
    if ((double)x > est) x = x - 1;
    for (tries = 0; tries < 12; tries = tries + 1) {
        nd = okay_scaled_digits(m, e, p - 1 - x, 0, digits);
        if (nd > p) x = x + 1;
        else if (nd < p) x = x - 1;
        else break;
    }
    nd = okay_scaled_digits(m, e, p - 1 - x, 1, digits);
    if (nd > p) x = x + 1; /* the digits are 1 and zeros: the first p of them stand */
    return x;
}

/* One floating conversion (f F e E g G) of the magnitude of v into out; returns the length. alt is the # flag. */
static int okay_format_float(double v, char spec, int prec, int alt, char *out) {
    unsigned long long bits;
    unsigned long long m;
    int bexp;
    int e;
    int n;
    int i;
    int x;
    char digits[700];
    int nd;
    int upper;
    int gstyle;
    int strip;
    bits = *(unsigned long long *)&v;
    bexp = (int)((bits >> 52) & 2047);
    m = bits & 4503599627370495ull;
    upper = spec == 'F' || spec == 'E' || spec == 'G';
    if (bexp == 2047) {
        char *word;
        word = m != 0 ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf");
        for (i = 0; i < 3; i = i + 1) out[i] = word[i];
        return 3;
    }
    if (bexp == 0) e = -1074;
    else {
        m = m | 4503599627370496ull;
        e = bexp - 1075;
    }
    if (prec > 340) prec = 340;
    gstyle = spec == 'g' || spec == 'G';
    strip = 0;
    if (gstyle) {
        int p;
        p = prec == 0 ? 1 : prec;
        /* the exponent the %e form would have with p significant digits (7.21.6.1 p8) */
        x = m != 0 ? okay_decimal_exponent(m, e, p, digits) : 0;
        if (p > x && x >= -4) {
            spec = upper ? 'F' : 'f';
            prec = p - 1 - x;
        } else {
            spec = upper ? 'E' : 'e';
            prec = p - 1;
        }
        strip = !alt;
    }
    n = 0;
    if (spec == 'f' || spec == 'F') {
        nd = okay_scaled_digits(m, e, prec, 1, digits);
        if (nd <= prec) {
            out[n] = '0';
            n = n + 1;
        } else {
            for (i = 0; i < nd - prec; i = i + 1) {
                out[n] = digits[i];
                n = n + 1;
            }
        }
        if (prec > 0 || alt) {
            out[n] = '.';
            n = n + 1;
        }
        for (i = 0; i < prec; i = i + 1) {
            int at;
            at = nd - prec + i;
            out[n] = at >= 0 ? digits[at] : '0';
            n = n + 1;
        }
    } else {
        x = 0;
        if (m == 0) {
            for (i = 0; i <= prec; i = i + 1) digits[i] = '0';
        } else {
            x = okay_decimal_exponent(m, e, prec + 1, digits);
        }
        out[n] = digits[0];
        n = n + 1;
        if (prec > 0 || alt) {
            out[n] = '.';
            n = n + 1;
        }
        for (i = 1; i <= prec; i = i + 1) {
            out[n] = digits[i];
            n = n + 1;
        }
    }
    if (strip) {
        int dot;
        int end;
        int ex;
        dot = -1;
        end = n;
        for (i = 0; i < n; i = i + 1)
            if (out[i] == '.') dot = i;
        if (dot >= 0) {
            while (end > dot + 1 && out[end - 1] == '0') end = end - 1;
            if (end == dot + 1) end = dot;
        }
        n = end;
        ex = spec == 'e' || spec == 'E';
        if (!ex) return n;
    }
    if (spec == 'e' || spec == 'E') {
        int ax;
        out[n] = upper ? 'E' : 'e';
        n = n + 1;
        out[n] = x < 0 ? '-' : '+';
        n = n + 1;
        ax = x < 0 ? -x : x;
        if (ax >= 100) {
            out[n] = (char)('0' + ax / 100);
            n = n + 1;
        }
        out[n] = (char)('0' + (ax / 10) % 10);
        n = n + 1;
        out[n] = (char)('0' + ax % 10);
        n = n + 1;
    }
    return n;
}

int format_out(char *buf, unsigned int cap, char *fmt, va_list ap) {
    unsigned int n;
    n = 0;
    /* n counts every character of the text; only those that fit (with the terminating zero) are stored. */
    while (fmt[0] != 0) {
        if (fmt[0] != '%') {
            if (n + 1 < cap) buf[n] = fmt[0];
            n = n + 1;
            fmt = fmt + 1;
        } else {
            int left;
            int alt;
            char fbuf[720];
            int plus;
            int zero;
            int space;
            int width;
            int prec;
            int has_prec;
            char spec;
            char tmp[64];
            char rev[32];
            int tn;
            int ri;
            int sign;
            int pad;
            int i;
            char fill;
            unsigned long long u;
            unsigned int base;
            unsigned int digit;
            long long v;
            int wide;
            int upper;
            char *s;
            char *src;
            double fval;
            left = 0;
            alt = 0;
            plus = 0;
            zero = 0;
            space = 0;
            width = 0;
            prec = 6;
            has_prec = 0;
            wide = 0;
            upper = 0;
            src = tmp;
            fmt = fmt + 1;
            if (fmt[0] == '%') {
                if (n + 1 < cap) buf[n] = '%';
                n = n + 1;
                fmt = fmt + 1;
            } else {
                while (fmt[0] == '-' || fmt[0] == '+' || fmt[0] == '0' || fmt[0] == ' ' || fmt[0] == '#') {
                    if (fmt[0] == '#') alt = 1;
                    if (fmt[0] == '-') left = 1;
                    if (fmt[0] == '+') plus = 1;
                    if (fmt[0] == '0') zero = 1;
                    if (fmt[0] == ' ') space = 1;
                    fmt = fmt + 1;
                }
                /* A '*' takes the width or the precision from the next int argument (7.21.6.1 5; Round 42: before, '*'
                 * was not read, so "%.*f" took the precision's int as the value: the engine's AppendNum printed
                 * garbage). A negative width is the '-' flag and its size; a negative precision is as if none. */
                if (fmt[0] == '*') {
                    width = va_arg(ap, int);
                    if (width < 0) {
                        left = 1;
                        width = -width;
                    }
                    fmt = fmt + 1;
                }
                while (fmt[0] >= '0' && fmt[0] <= '9') {
                    width = width * 10 + (fmt[0] - '0');
                    fmt = fmt + 1;
                }
                if (fmt[0] == '.') {
                    has_prec = 1;
                    prec = 0;
                    fmt = fmt + 1;
                    if (fmt[0] == '*') {
                        prec = va_arg(ap, int);
                        if (prec < 0) {
                            has_prec = 0;
                            prec = 6;
                        }
                        fmt = fmt + 1;
                    }
                    while (fmt[0] >= '0' && fmt[0] <= '9') {
                        prec = prec * 10 + (fmt[0] - '0');
                        fmt = fmt + 1;
                    }
                }
                while (fmt[0] == 'l' || fmt[0] == 'h' || fmt[0] == 'z' || fmt[0] == 'j' || fmt[0] == 't') {
                    /* ll, z, j and t are 64 bits wide; l and h are 32 bits or less on Windows. */
                    if ((fmt[0] == 'l' && fmt[1] == 'l') || fmt[0] == 'z' || fmt[0] == 'j' || fmt[0] == 't') wide = 1;
                    fmt = fmt + 1;
                }
                spec = fmt[0];
                if (spec == 0) break;
                fmt = fmt + 1;
                tn = 0;
                sign = 0;
                base = 0;
                u = 0;
                if (spec == 'd' || spec == 'i') {
                    if (wide) v = va_arg(ap, long long);
                    else v = va_arg(ap, int);
                    if (v < 0) {
                        sign = '-';
                        v = -v;
                    } else if (plus) sign = '+';
                    else if (space) sign = ' ';
                    u = v;
                    base = 10;
                } else if (spec == 'u') {
                    if (wide) u = va_arg(ap, unsigned long long);
                    else u = va_arg(ap, unsigned int);
                    base = 10;
                } else if (spec == 'x' || spec == 'X') {
                    if (wide) u = va_arg(ap, unsigned long long);
                    else u = va_arg(ap, unsigned int);
                    base = 16;
                    if (spec == 'X') upper = 1;
                } else if (spec == 'p') {
                    /* A pointer (7.21.6.1 8; Round 43, before written as the letter p): Microsoft's runtime prints the
                     * address as 16 upper-case hexadecimal digits, zeros in front, no 0x. */
                    u = (unsigned long long)va_arg(ap, void *);
                    base = 16;
                    upper = 1;
                    has_prec = 1;
                    prec = 16;
                } else if (spec == 'c') {
                    v = va_arg(ap, int);
                    tmp[0] = v;
                    tn = 1;
                } else if (spec == 's') {
                    /* The text is written from where it is, at any length (Round 35; before, it went through the
                       64-byte tmp and was cut at 60 characters). */
                    s = va_arg(ap, char *);
                    src = s;
                    while (s[tn] != 0 && (has_prec == 0 || tn < prec)) tn = tn + 1;
                } else if (spec == 'f' || spec == 'F' || spec == 'e' || spec == 'E' || spec == 'g' || spec == 'G') {
                    fval = va_arg(ap, double);
                    if ((*(unsigned long long *)&fval) >> 63) {
                        sign = '-';
                        fval = -fval;
                    } else if (plus) sign = '+';
                    else if (space) sign = ' ';
                    tn = okay_format_float(fval, spec, has_prec ? prec : 6, alt, fbuf);
                    src = fbuf;
                } else {
                    tmp[0] = spec;
                    tn = 1;
                }
                if (base != 0) {
                    int nonzero;
                    nonzero = u != 0;
                    ri = 0;
                    if (u == 0 && !(has_prec && prec == 0)) {
                        rev[0] = '0';
                        ri = 1;
                    }
                    while (u != 0 && ri < 30) {
                        digit = u % base;
                        if (digit < 10) rev[ri] = '0' + digit;
                        else if (upper) rev[ri] = 'A' + digit - 10;
                        else rev[ri] = 'a' + digit - 10;
                        ri = ri + 1;
                        u = u / base;
                    }
                    /* The precision is the least number of digits (7.21.6.1 8; Round 43: it was not applied, "%.4x" of
                     * 0x1f gave "1f"), and '#' puts 0x or 0X before a hexadecimal value that is not zero. With a
                     * precision the '0' flag is not used. */
                    if (has_prec) zero = 0;
                    if (alt && base == 16 && nonzero && spec != 'p') {
                        tmp[tn] = '0';
                        tmp[tn + 1] = spec == 'X' ? 'X' : 'x';
                        tn = tn + 2;
                    }
                    while (has_prec && ri < prec && ri < 30) {
                        rev[ri] = '0';
                        ri = ri + 1;
                    }
                    while (ri > 0 && tn < 40) {
                        ri = ri - 1;
                        tmp[tn] = rev[ri];
                        tn = tn + 1;
                    }
                }
                pad = width - tn;
                if (sign != 0) pad = pad - 1;
                if (pad < 0) pad = 0;
                if (left) fill = ' ';
                else if (zero) fill = '0';
                else fill = ' ';
                if (left == 0) {
                    if (zero && sign != 0) {
                        if (n + 1 < cap) buf[n] = sign;
                        n = n + 1;
                        sign = 0;
                    }
                    while (pad > 0) {
                        if (n + 1 < cap) buf[n] = fill;
                        n = n + 1;
                        pad = pad - 1;
                    }
                }
                if (sign != 0) {
                    if (n + 1 < cap) buf[n] = sign;
                    n = n + 1;
                }
                i = 0;
                while (i < tn) {
                    if (n + 1 < cap) buf[n] = src[i];
                    n = n + 1;
                    i = i + 1;
                }
                if (left) {
                    while (pad > 0) {
                        if (n + 1 < cap) buf[n] = ' ';
                        n = n + 1;
                        pad = pad - 1;
                    }
                }
            }
        }
    }
    if (cap == 0) return n;
    if (n < cap) buf[n] = 0;
    else buf[cap - 1] = 0;
    return n;
}

int printf(char *fmt, ...) {
    char out[1024];
    unsigned int wrote;
    int count;
    va_list ap;
    va_start(ap, fmt);
    count = format_out(out, 1024, fmt, ap);
    va_end(ap);
    WriteFile(GetStdHandle(0xFFFFFFF5), out, count < 1024 ? count : 1023, &wrote, 0);
    return count;
}

int snprintf(char *buf, unsigned int cap, char *fmt, ...) {
    int count;
    va_list ap;
    va_start(ap, fmt);
    count = format_out(buf, cap, fmt, ap);
    va_end(ap);
    return count;
}

/* sscanf (Round 40), written from the fscanf conversion description in ISO/IEC 9899 7.21.6.2: white space in the format
 * matches any amount of white space (none too); another ordinary character must match itself; a conversion skips white
 * space first (not %c, %[ and %n), reads at most its width of characters (all that fit, without a width), and stores
 * through the next pointer unless it is written %*. Conversions d i u o x X (with hh h l ll j z t), a e f g E G (with l
 * and L: float, double), s c [ (a scan set, ^ and ranges), n and %%. The result is the number of items stored, or -1
 * when the input ends before the first conversion. Own limits: no wide characters (%ls, %lc) and no %p.
 */
unsigned long long strtoull(char *s, char **end, int base);
double strtod(char *s, char **end);

static int scan_space(int c) { return c == 32 || (c >= 9 && c <= 13); }

static int scan_in_set(char *set, char *set_end, int c) {
    int negate;
    int found;
    char *p;
    negate = 0;
    found = 0;
    p = set;
    if (p < set_end && *p == '^') {
        negate = 1;
        p = p + 1;
    }
    while (p < set_end) {
        if (p + 2 < set_end && p[1] == '-' && p != set + negate) {
            if (c >= (unsigned char)p[0] && c <= (unsigned char)p[2]) found = 1;
            p = p + 3;
        } else {
            if (c == (unsigned char)p[0]) found = 1;
            p = p + 1;
        }
    }
    return negate ? !found : found;
}

int sscanf(char *str, char *fmt, ...) {
    va_list ap;
    char *in;
    int stored;
    int any;
    va_start(ap, fmt);
    in = str;
    stored = 0;
    any = 0;
    while (*fmt != 0) {
        int suppress;
        int width;
        int size;
        char spec;
        if (scan_space((unsigned char)*fmt)) {
            while (scan_space((unsigned char)*fmt)) fmt = fmt + 1;
            while (scan_space((unsigned char)*in)) in = in + 1;
            continue;
        }
        if (*fmt != '%' || fmt[1] == '%') {
            if (*fmt == '%') {
                fmt = fmt + 1;
                while (scan_space((unsigned char)*in)) in = in + 1;
            }
            if (*in == 0) {
                if (!any) stored = -1;
                break;
            }
            if (*in != *fmt) break;
            in = in + 1;
            fmt = fmt + 1;
            continue;
        }
        fmt = fmt + 1;
        suppress = 0;
        if (*fmt == '*') {
            suppress = 1;
            fmt = fmt + 1;
        }
        width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt = fmt + 1;
        }
        /* size: 1 char, 2 short, 4 int (and float), 8 long long (and double), 16 long double (a double here) */
        size = 4;
        if (*fmt == 'h') {
            size = 2;
            fmt = fmt + 1;
            if (*fmt == 'h') {
                size = 1;
                fmt = fmt + 1;
            }
        } else if (*fmt == 'l') {
            size = 8;
            fmt = fmt + 1;
            if (*fmt == 'l') fmt = fmt + 1;
        } else if (*fmt == 'j' || *fmt == 'z' || *fmt == 't' || *fmt == 'L') {
            size = *fmt == 'L' ? 16 : 8;
            fmt = fmt + 1;
        }
        spec = *fmt;
        if (spec == 0) break;
        fmt = fmt + 1;
        if (spec == 'n') {
            if (!suppress) {
                int *np;
                np = va_arg(ap, int *);
                *np = (int)(in - str);
            }
            continue;
        }
        if (spec != 'c' && spec != '[')
            while (scan_space((unsigned char)*in)) in = in + 1;
        if (*in == 0) {
            if (!any) stored = -1;
            break;
        }
        any = 1;
        if (spec == 'c') {
            int k;
            char *dst;
            if (width == 0) width = 1;
            dst = suppress ? 0 : va_arg(ap, char *);
            for (k = 0; k < width; k = k + 1) {
                if (in[0] == 0) break;
                if (dst) dst[k] = in[0];
                in = in + 1;
            }
            if (k < width) break;
            if (!suppress) stored = stored + 1;
            continue;
        }
        if (spec == 's' || spec == '[') {
            char *set;
            char *set_end;
            char *dst;
            int k;
            set = fmt;
            set_end = fmt;
            if (spec == '[') {
                /* ']' right after '[' or '[^' is a member of the set */
                if (*set_end == '^') set_end = set_end + 1;
                if (*set_end == ']') set_end = set_end + 1;
                while (*set_end != 0 && *set_end != ']') set_end = set_end + 1;
                if (*set_end == 0) break;
                fmt = set_end + 1;
            }
            dst = suppress ? 0 : va_arg(ap, char *);
            k = 0;
            while (in[0] != 0 && (width == 0 || k < width)) {
                if (spec == 's' && scan_space((unsigned char)in[0])) break;
                if (spec == '[' && !scan_in_set(set, set_end, (unsigned char)in[0])) break;
                if (dst) dst[k] = in[0];
                k = k + 1;
                in = in + 1;
            }
            if (k == 0) break;
            if (dst) dst[k] = 0;
            if (!suppress) stored = stored + 1;
            continue;
        }
        {
            /* A number: the longest prefix that has the form of one (7.21.6.2 p9), at most `width` characters, copied
             * out and read by strtoull or strtod. */
            char buf[80];
            int n;
            int limit;
            int is_float;
            int base;
            char *end;
            limit = width > 0 && width < 79 ? width : 79;
            n = 0;
            is_float = spec == 'a' || spec == 'e' || spec == 'f' || spec == 'g' || spec == 'E' || spec == 'G' ||
                       spec == 'A' || spec == 'F';
            base = spec == 'o' ? 8 : (spec == 'x' || spec == 'X') ? 16 : spec == 'i' ? 0 : 10;
            if (!is_float && spec != 'd' && spec != 'i' && spec != 'u' && spec != 'o' && spec != 'x' && spec != 'X')
                break;
            if (n < limit && (in[n] == '-' || in[n] == '+')) {
                buf[n] = in[n];
                n = n + 1;
            }
            if (is_float) {
                int digits;
                digits = 0;
                while (n < limit && in[n] >= '0' && in[n] <= '9') {
                    buf[n] = in[n];
                    n = n + 1;
                    digits = 1;
                }
                if (n < limit && in[n] == '.') {
                    buf[n] = in[n];
                    n = n + 1;
                    while (n < limit && in[n] >= '0' && in[n] <= '9') {
                        buf[n] = in[n];
                        n = n + 1;
                        digits = 1;
                    }
                }
                if (digits && n < limit && (in[n] == 'e' || in[n] == 'E')) {
                    int mark;
                    mark = n;
                    buf[n] = in[n];
                    n = n + 1;
                    if (n < limit && (in[n] == '-' || in[n] == '+')) {
                        buf[n] = in[n];
                        n = n + 1;
                    }
                    if (n < limit && in[n] >= '0' && in[n] <= '9') {
                        while (n < limit && in[n] >= '0' && in[n] <= '9') {
                            buf[n] = in[n];
                            n = n + 1;
                        }
                    } else {
                        n = mark;
                    }
                }
                if (!digits) break;
            } else {
                int digits;
                digits = 0;
                if ((base == 16 || base == 0) && n + 1 < limit && in[n] == '0' && (in[n + 1] == 'x' || in[n + 1] == 'X')) {
                    buf[n] = in[n];
                    buf[n + 1] = in[n + 1];
                    n = n + 2;
                    base = 16;
                } else if (base == 0) {
                    base = in[n] == '0' ? 8 : 10;
                }
                while (n < limit) {
                    int c;
                    int d;
                    c = (unsigned char)in[n];
                    d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : 99;
                    if (d >= base) break;
                    buf[n] = in[n];
                    n = n + 1;
                    digits = 1;
                }
                if (!digits) break;
            }
            buf[n] = 0;
            in = in + n;
            if (suppress) continue;
            if (is_float) {
                double dv;
                dv = strtod(buf, &end);
                if (size == 4) {
                    float *fp;
                    fp = va_arg(ap, float *);
                    *fp = (float)dv;
                } else {
                    double *dp;
                    dp = va_arg(ap, double *);
                    *dp = dv;
                }
            } else {
                unsigned long long uv;
                int neg;
                char *digits_at;
                neg = buf[0] == '-';
                digits_at = buf[0] == '-' || buf[0] == '+' ? buf + 1 : buf;
                uv = strtoull(digits_at, &end, base);
                if (neg) uv = 0 - uv;
                if (size == 1) {
                    char *cp;
                    cp = va_arg(ap, char *);
                    *cp = (char)uv;
                } else if (size == 2) {
                    short *sp;
                    sp = va_arg(ap, short *);
                    *sp = (short)uv;
                } else if (size == 4) {
                    int *ip;
                    ip = va_arg(ap, int *);
                    *ip = (int)uv;
                } else {
                    long long *lp;
                    lp = va_arg(ap, long long *);
                    *lp = (long long)uv;
                }
            }
            stored = stored + 1;
        }
    }
    va_end(ap);
    return stored;
}

int puts(char *s) { return printf("%s\n", s); }

/* The C runtime's three standard streams (Round 36), for programs that write to stderr or stdout through a FILE:
 * __acrt_iob_func(i) gives stream i (0 stdin, 1 stdout, 2 stderr; the UCRT entry point <cstdio> names), and fprintf,
 * fputs, fputc, fwrite and fflush write to stdout and stderr through WriteFile on the process's standard handles
 * (STD_OUTPUT_HANDLE -11, STD_ERROR_HANDLE -12, Microsoft's GetStdHandle documentation). Own minimal version: these
 * streams only, no buffering (fflush does nothing), and nothing is read from stdin. Written from ISO/IEC 9899 7.21.
 */
unsigned int strlen(char *s);
void *malloc(unsigned long long n);
void free(void *p);
static int okay_streams[3] = {0, 1, 2};

void *__acrt_iob_func(unsigned int index) { return index < 3 ? (void *)&okay_streams[index] : 0; }

/* A stream opened by fopen (runtime/stdio.c, Round 42) starts with this head: `which` is 3, and its own write and flush
 * functions are reached through it, so this file does not name stdio.c's functions (a program that only prints does not
 * import the file functions). The three standard streams are the ints 0, 1 and 2 above. */
struct okay_stream_head {
    int which;
    long long (*write)(void *stream, char *data, unsigned long long n);
    int (*flush)(void *stream);
};

/* Writes n bytes to a stream; the count written. */
static long long okay_stream_out(void *stream, char *data, unsigned long long n) {
    int which;
    unsigned int wrote;
    which = stream ? *(int *)stream : 1;
    if (which == 3) return ((struct okay_stream_head *)stream)->write(stream, data, n);
    wrote = 0;
    if (n == 0) return 0;
    WriteFile(GetStdHandle(which == 2 ? 0xFFFFFFF4 : 0xFFFFFFF5), data, (unsigned int)n, &wrote, 0);
    return (long long)wrote;
}

/* Round 42: a text longer than the 1024-byte buffer is formatted again into one of its full length (before, it was cut
 * at 1023 bytes). */
int fprintf(void *stream, char *fmt, ...) {
    char out[1024];
    char *big;
    int count;
    va_list ap;
    va_start(ap, fmt);
    count = format_out(out, 1024, fmt, ap);
    va_end(ap);
    if (count < 0) return count;
    if (count < 1024) {
        okay_stream_out(stream, out, (unsigned long long)count);
        return count;
    }
    big = (char *)malloc((unsigned long long)count + 1);
    if (!big) return -1;
    va_start(ap, fmt);
    format_out(big, (unsigned int)count + 1, fmt, ap);
    va_end(ap);
    okay_stream_out(stream, big, (unsigned long long)count);
    free(big);
    return count;
}

unsigned long long fwrite(void *data, unsigned long long size, unsigned long long count, void *stream) {
    long long wrote;
    if (size == 0 || count == 0) return 0;
    wrote = okay_stream_out(stream, (char *)data, size * count);
    if (wrote <= 0) return 0;
    return (unsigned long long)wrote / size;
}

/* The console objects of okay-ms's <iostream> (cout is 1, cerr and clog 2) write through this (Round 41): the same
 * standard handles, unbuffered. Returns the bytes written. */
long long __okay_console_write(int which, char *data, long long n) {
    unsigned int wrote = 0;
    if (n <= 0) return 0;
    WriteFile(GetStdHandle(which == 2 ? 0xFFFFFFF4 : 0xFFFFFFF5), data, (unsigned int)n, &wrote, 0);
    return (long long)wrote;
}

int fputs(char *s, void *stream) {
    unsigned long long n;
    n = strlen(s);
    if (n == 0) return 0;
    return okay_stream_out(stream, s, n) == (long long)n ? 0 : -1;
}

int fputc(int c, void *stream) {
    char one = (char)c;
    return okay_stream_out(stream, &one, 1) == 1 ? (c & 255) : -1;
}

int putc(int c, void *stream) { return fputc(c, stream); }

extern void (*__okay_stream_flush_all)(void);
/* fflush(NULL) flushes every output stream (7.21.5.2 2; Round 43). */
int fflush(void *stream) {
    if (stream && *(int *)stream == 3) return ((struct okay_stream_head *)stream)->flush(stream);
    if (!stream && __okay_stream_flush_all) __okay_stream_flush_all();
    return 0;
}

