#!/usr/bin/env python3
"""Works out every number okay.math (okayscript/okay/math.okay) uses and writes them as OkayScript constants.

    python3 gen_math_tables.py            print the generated block
    python3 gen_math_tables.py --write    replace the block between the GENERATED markers in okayscript/okay/math.okay
    python3 gen_math_tables.py --check    exit 1 if the block in math.okay differs from what this script makes

Only the Python standard library is used (integers, fractions, decimal). Nothing is copied from another library: every
number is computed here from its definition.

* pi: Machin's formula pi/4 = 4 atan(1/5) - atan(1/239) in exact integer arithmetic (1600 bits). From it 2/pi (the bits
  the Payne-Hanek reduction reads, 1280 of them) and the pieces of pi/2 the Cody-Waite reduction subtracts.
* ln 2 = 2 atanh(1/3), ln 10 = ln 2 * 3 + 2 atanh(1/9) (10 = 8 * 1.25 and 1.25 = (1 + 1/9) / (1 - 1/9)), in integers.
* Tables: 2^(j/64) (exp), -ln(invc) for the 128 log intervals, atan(j/8). Each as a double-double: hi is the value
  rounded to the nearest double, lo the rest rounded again; the log table's hi is rounded to a multiple of 2^-42 so that
  e*LN2_HI + hi is exact.
* Polynomials: our own Remez exchange (minimax with a weight) on the remainder after the leading Taylor terms, whose
  exact series is known (for example (sin r - r) / r^3 as a series in z = r^2). The degree is the smallest whose weighted
  error, after rounding the coefficients to doubles, is below 2^-62 (2^-66 for the exp and log kernels, which pow
  needs). The achieved error is written next to each polynomial.
"""
import os
import sys
from decimal import Decimal, getcontext
from fractions import Fraction

getcontext().prec = 80
D = Decimal
BITS = 1600


# ---- constants in exact integer arithmetic (value * 2^BITS)
def atan_inv(n, bits):
    """atan(1/n) * 2^bits, by the Taylor series of atan, in integers (truncated; error below 2^(16) units)."""
    one = 1 << (bits + 16)
    total, term, k, n2 = 0, one // n, 0, n * n
    while term:
        total += term // (2 * k + 1) if k % 2 == 0 else -(term // (2 * k + 1))
        term //= n2
        k += 1
    return total >> 16


def atanh_inv(n, bits):
    """atanh(1/n) * 2^bits = sum 1 / ((2k+1) n^(2k+1))."""
    one = 1 << (bits + 16)
    total, term, k, n2 = 0, one // n, 0, n * n
    while term:
        total += term // (2 * k + 1)
        term //= n2
        k += 1
    return total >> 16


PI_I = 4 * (4 * atan_inv(5, BITS) - atan_inv(239, BITS))  # pi * 2^BITS
LN2_I = 2 * atanh_inv(3, BITS)
LN10_I = 3 * LN2_I + 2 * atanh_inv(9, BITS)
PI = Fraction(PI_I, 1 << BITS)
LN2 = Fraction(LN2_I, 1 << BITS)
LN10 = Fraction(LN10_I, 1 << BITS)


def dec(fr):
    return D(fr.numerator) / D(fr.denominator)


def to_double(fr):
    """Nearest double to a Fraction (ties to even), via Python's correctly rounded int/int division."""
    return fr.numerator / fr.denominator


def dd(fr):
    hi = to_double(fr)
    lo = to_double(fr - Fraction(hi))
    return hi, lo


def round_to_bits(fr, nbits):
    """fr rounded to nbits significant bits (as a Fraction)."""
    if fr == 0:
        return Fraction(0)
    neg = fr < 0
    a = -fr if neg else fr
    e = 0
    while a >= 2:
        a /= 2
        e += 1
    while a < 1:
        a *= 2
        e -= 1
    m = round(a * (1 << (nbits - 1)))
    v = Fraction(m, 1 << (nbits - 1)) * (Fraction(2) ** e)
    return -v if neg else v


def round_to_quantum(fr, q):
    return Fraction(round(fr / q)) * q


# ---- exp, ln, atan at high precision for the tables (decimal's exp and ln are correctly rounded; atan is our series)
def d_exp(x):
    return x.exp()


def d_ln(x):
    return x.ln()


def d_atan(x):
    # atan x = 2 atan(x / (1 + sqrt(1 + x^2))), twice, then the series
    halvings = 0
    while abs(x) > D("0.1"):
        x = x / (1 + (1 + x * x).sqrt())
        halvings += 1
    total, term, k, x2 = D(0), x, 0, x * x
    while abs(term) > D(10) ** -78:
        total += term / (2 * k + 1) if k % 2 == 0 else -term / (2 * k + 1)
        term *= x2
        k += 1
    return total * (2 ** halvings)


def frac_of_dec(d):
    return Fraction(d)


# ---- Remez exchange
def solve(a, b):
    n = len(b)
    m = [row[:] + [b[i]] for i, row in enumerate(a)]
    for c in range(n):
        p = max(range(c, n), key=lambda r: abs(m[r][c]))
        m[c], m[p] = m[p], m[c]
        for r in range(n):
            if r != c and m[r][c] != 0:
                f = m[r][c] / m[c][c]
                for k in range(c, n + 1):
                    m[r][k] -= f * m[c][k]
    return [m[i][n] / m[i][i] for i in range(n)]


def series_fn(coeffs):
    def f(z):
        total, zp = D(0), D(1)
        for c in coeffs:
            t = c * zp
            total += t
            if zp != 0 and abs(t) < D(10) ** -70 and abs(c) > 0:
                break
            zp *= z
        return total
    return f


def poly(c, z):
    r = D(0)
    for k in reversed(c):
        r = r * z + k
    return r


def remez(g, w, a, b, deg, iters=40):
    """Coefficients c0..c_deg minimizing max over [a,b] of |w(z) (g(z) - sum c_k z^k)|."""
    a, b = D(a), D(b)
    n = deg + 2
    import math
    ref = [(a + b) / 2 - (b - a) / 2 * D(math.cos(math.pi * i / (n - 1))) for i in range(n)]
    ref = [z if w(z) != 0 else z + (b - a) / 10 ** 6 for z in ref]  # a weight of 0 (at r = 0) is no reference point
    grid_n = 4000
    grid = [(a + b) / 2 - (b - a) / 2 * D(math.cos(math.pi * i / (grid_n - 1))) for i in range(grid_n)]
    grid = [z if w(z) != 0 else z + (b - a) / 10 ** 6 for z in grid]
    gg = [g(z) for z in grid]
    ww = [w(z) for z in grid]
    c = None
    for _ in range(iters):
        rows = [[z ** k if k else D(1) for k in range(deg + 1)] + [D((-1) ** i) / w(z)] for i, z in enumerate(ref)]
        sol = solve(rows, [g(z) for z in ref])
        c = sol[:-1]
        err = [ww[i] * (gg[i] - poly(c, z)) for i, z in enumerate(grid)]
        # runs of one sign; the largest |err| of each run
        runs = []
        start = 0
        for i in range(1, grid_n + 1):
            if i == grid_n or (err[i] >= 0) != (err[start] >= 0):
                best = max(range(start, i), key=lambda j: abs(err[j]))
                runs.append(best)
                start = i
        while len(runs) > n:
            if abs(err[runs[0]]) < abs(err[runs[-1]]):
                runs.pop(0)
            else:
                runs.pop()
        if len(runs) < n:
            break
        new_ref = [grid[j] for j in runs]
        hi = max(abs(err[j]) for j in runs)
        lo = min(abs(err[j]) for j in runs)
        ref = new_ref
        if hi - lo < hi / D(1000):
            break
    return c


def max_weighted_error(g, w, a, b, coeffs, samples=6000):
    a, b = D(a), D(b)
    worst = D(0)
    for i in range(samples + 1):
        z = a + (b - a) * i / samples
        e = abs(w(z) * (g(z) - poly(coeffs, z)))
        if e > worst:
            worst = e
    return worst


def fit_rounded(g, w, a, b, deg):
    """Remez, then the coefficients rounded to doubles one at a time from the lowest, refitting the rest after each
    (the rounding error of c0 is then partly made up by the others)."""
    fixed = []
    for i in range(deg + 1):
        def gi(z, i=i, fixed=tuple(fixed)):
            return (g(z) - poly([D(x) for x in fixed], z)) / z ** i if i else g(z)
        def wi(z, i=i):
            return w(z) * abs(z) ** i if i else w(z)
        c = remez(gi, wi, a, b, deg - i)
        fixed.append(float(c[0]))  # float(Decimal) rounds correctly
    return fixed


def fit(name, g, w, a, b, target_log2, max_deg=14):
    for deg in range(1, max_deg + 1):
        cd = fit_rounded(g, w, a, b, deg)
        err = max_weighted_error(g, w, a, b, [D(x) for x in cd])
        if err > 0 and err.ln() / D(2).ln() < target_log2:
            return cd, err
    raise SystemExit(name + ": no degree up to %d reaches 2^%d" % (max_deg, target_log2))


def log2_of(err):
    return float(err.ln() / D(2).ln()) if err > 0 else -999.0


# ---- the numbers
def fact(n):
    r = 1
    for i in range(2, n + 1):
        r *= i
    return r


def make():
    out = []
    lit = lambda x: fmt(x)

    # constants
    pi_hi, pi_lo = dd(PI)
    pio2_hi, pio2_lo = dd(PI / 2)
    e_val = to_double(frac_of_dec(D(1).exp()))
    out.append("// pi, pi/2 and the others as double-doubles (hi + lo); LN2_HI has 42 bits so e * LN2_HI is exact.")
    consts = [
        ("PI_HI", pi_hi), ("PI_LO", pi_lo), ("PIO2_HI", pio2_hi), ("PIO2_LO", pio2_lo),
        ("E_VALUE", e_val), ("TAU_VALUE", to_double(2 * PI)),
    ]
    ln2_42 = round_to_bits(LN2, 42)
    consts += [("LN2_HI", float(ln2_42)), ("LN2_LO", to_double(LN2 - ln2_42))]
    consts += [("LN2_FULL_HI", dd(LN2)[0]), ("LN2_FULL_LO", dd(LN2)[1])]
    consts += [("INV_LN2_HI", dd(1 / LN2)[0]), ("INV_LN2_LO", dd(1 / LN2)[1])]
    consts += [("INV_LN10_HI", dd(1 / LN10)[0]), ("INV_LN10_LO", dd(1 / LN10)[1])]
    # exp: k = round(z * 64 / ln 2); ln2/64 split so that k * LN2N_HI is exact for |k| < 2^17
    ln2n = LN2 / 64
    ln2n_hi = round_to_bits(ln2n, 36)
    consts += [("INV_LN2N", to_double(64 / LN2)), ("LN2N_HI", float(ln2n_hi)), ("LN2N_LO", to_double(ln2n - ln2n_hi))]
    # Cody-Waite pi/2 in four pieces: three of 33 bits (k * piece exact for k < 2^20) and the rest
    rest = PI / 2
    pieces = []
    for i in range(3):
        p = round_to_bits(rest, 33)
        pieces.append(float(p))
        assert Fraction(float(p)) == p
        rest -= p
    pieces.append(to_double(rest))
    for i, p in enumerate(pieces):
        consts.append(("CW_PIO2_%d" % (i + 1), p))
    consts.append(("INV_PIO2", to_double(2 / PI)))
    consts += [("PIO4", to_double(PI / 4)), ("PI3O4", to_double(3 * PI / 4))]
    # the public constants: f64 nearest, and the f32 nearest (24 bits; written as the double it equals exactly)
    e_exact = Fraction(D(1).exp())
    consts += [("PI_F32_VALUE", float(round_to_bits(PI, 24))), ("TAU_F32_VALUE", float(round_to_bits(2 * PI, 24))),
               ("E_F32_VALUE", float(round_to_bits(e_exact, 24)))]
    for n, v in consts:
        out.append("const double %s = %s" % (n, lit(v)))

    # 2/pi, 1280 bits after the binary point, as 40 words of 32 bits
    words = 40
    two_over_pi = (2 << (2 * BITS)) // PI_I  # floor(2/pi * 2^BITS)
    bits = two_over_pi >> (BITS - 32 * words)
    w = [(bits >> (32 * (words - 1 - i))) & 0xFFFFFFFF for i in range(words)]
    out.append("")
    out.append("// The bits of 2/pi after the binary point, 32 to a word, most significant first (Payne-Hanek reduction).")
    out.append("const unsigned long[%d] TWO_OVER_PI = [%s]" % (words, wrap([str(x) for x in w])))

    # exp table 2^(j/64)
    hi, lo = [], []
    for j in range(64):
        v = frac_of_dec(d_exp(dec(LN2) * j / 64))
        h, l = dd(v)
        hi.append(h)
        lo.append(l)
    out.append("")
    out.append("// 2^(j/64) for j = 0..63 as hi + lo.")
    out.append("const double[64] EXP_T_HI = [%s]" % wrap([lit(x) for x in hi]))
    out.append("const double[64] EXP_T_LO = [%s]" % wrap([lit(x) for x in lo]))

    # log table: interval j of the significand m in [1, 2) is [1 + j/128, 1 + (j+1)/128); from j = 53 on, m/2 is used
    invc, lhi, llo = [], [], []
    q = Fraction(1, 1 << 42)
    for j in range(128):
        if j == 0 or j == 127:
            ic = 1.0
        else:
            c = 1 + Fraction(2 * j + 1, 256)
            if j >= LOG_HALF_FROM:
                c = c / 2
            ic = to_double(1 / c)
        invc.append(ic)
        t = -frac_of_dec(d_ln(D(ic)))  # log(1 / invc)
        th = round_to_quantum(t, q)
        assert Fraction(float(th)) == th
        lhi.append(float(th))
        llo.append(to_double(t - th))
    out.append("")
    out.append("// log: for interval j (top 7 bits of the significand), 1/c rounded, and log(c') = -log(invc) as hi + lo with hi")
    out.append("// a multiple of 2^-42. Intervals %d..126 use m/2; 0 and 127 use 1 (x near 1 is reduced exactly)." % LOG_HALF_FROM)
    out.append("const double[128] LOG_INVC = [%s]" % wrap([lit(x) for x in invc]))
    out.append("const double[128] LOG_C_HI = [%s]" % wrap([lit(x) for x in lhi]))
    out.append("const double[128] LOG_C_LO = [%s]" % wrap([lit(x) for x in llo]))

    # atan(j/8)
    ahi, alo = [], []
    for j in range(9):
        v = frac_of_dec(d_atan(D(j) / 8))
        h, l = dd(v)
        ahi.append(h)
        alo.append(l)
    out.append("")
    out.append("// atan(j/8) for j = 0..8 as hi + lo.")
    out.append("const double[9] ATAN_C_HI = [%s]" % wrap([lit(x) for x in ahi]))
    out.append("const double[9] ATAN_C_LO = [%s]" % wrap([lit(x) for x in alo]))

    # polynomials
    out.append("")
    polys = []
    # sin r = r + r^3 S(z), z = r^2, |r| <= pi/4 (and a little): weight z (relative to sin r ~ r)
    zmax = D("0.7860") ** 2
    gs = series_fn([D((-1) ** n) / fact(2 * n + 1) for n in range(1, 40)])
    polys.append(("SIN", fit("sin", gs, lambda z: z, 0, zmax, -58)))
    # cos r = 1 - z/2 + z^2 C(z): weight z^2 (cos r >= 0.7)
    gc = series_fn([D((-1) ** n) / fact(2 * n) for n in range(2, 40)])
    polys.append(("COS", fit("cos", gc, lambda z: z * z, 0, zmax, -58)))
    # exp(r) - 1 = r + r^2/2 + r^3 Q(r), |r| <= ln2/128 + margin: weight |r|^3 (relative to 2^(j/64) ~ 1)
    ge = series_fn([D(1) / fact(n) for n in range(3, 40)])
    polys.append(("EXP", fit("exp", ge, lambda r: abs(r) ** 3, D("-0.00545"), D("0.00545"), -66)))
    # log(1 + r) = r - r^2/2 + r^3 P(r), r in the reduced range: weight r^2 (relative to log(1 + r) ~ r)
    gl = series_fn([D((-1) ** (n + 1)) / n for n in range(3, 60)])
    polys.append(("LOG", fit("log", gl, lambda r: r * r, D("-0.0041"), D("0.0079"), -66)))
    # atan t = t + t^3 A(z), |t| <= 1/16: weight z
    ga = series_fn([D((-1) ** n) / (2 * n + 1) for n in range(1, 60)])
    polys.append(("ATAN", fit("atan", ga, lambda z: z, 0, D(1) / 256, -62)))
    for name, (c, err) in polys:
        out.append("// %s: %d coefficients, weighted error after rounding 2^%.1f" % (name, len(c), log2_of(err)))
        for i, x in enumerate(c):
            out.append("const double %s_C%d = %s" % (name, i, lit(x)))
    return "\n".join(out) + "\n"


LOG_HALF_FROM = 53  # 1 + 53/128 = 1.4140625, just below sqrt(2)


def fmt(x):
    r = repr(float(x))
    if r in ("inf", "-inf", "nan"):
        raise SystemExit("not finite: " + r)
    assert float(r) == x
    return r


def wrap(items, width=112, indent="    "):
    lines, cur = [], ""
    for it in items:
        piece = it + ", "
        if len(indent + cur + piece) > width:
            lines.append(indent + cur.rstrip())
            cur = ""
        cur += piece
    lines.append(indent + cur.rstrip().rstrip(","))
    return "\n" + "\n".join(lines) + "\n"


BEGIN = "// ---- BEGIN GENERATED by okayscript/native/tests/math/gen_math_tables.py (do not edit by hand)"
END = "// ---- END GENERATED"


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    path = os.path.normpath(os.path.join(here, "..", "..", "..", "okay", "math.okay"))
    block = make()
    if len(sys.argv) > 1 and sys.argv[1] in ("--write", "--check"):
        text = open(path).read()
        a = text.index(BEGIN)
        b = text.index(END)
        new = text[:a] + BEGIN + "\n" + block + text[b:]
        if sys.argv[1] == "--write":
            open(path, "w").write(new)
        elif new != text:
            print("math.okay's generated block is out of date: run gen_math_tables.py --write")
            sys.exit(1)
        return
    sys.stdout.write(block)


if __name__ == "__main__":
    main()
