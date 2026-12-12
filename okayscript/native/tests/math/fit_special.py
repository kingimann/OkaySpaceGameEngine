#!/usr/bin/env python3
"""The coefficients of okay.math's Erf, Erfc, Gamma and LogGamma (design note 180), worked out here: every value is
computed in 80-digit decimal arithmetic from its definition (pi by Machin's formula; erf by its Taylor series; erfc for
x >= 3 by Laplace's continued fraction; ln Gamma by Stirling's series with Bernoulli numbers from their recurrence, at
z + 40, and the recurrence back; Euler's gamma as -digamma(1) the same way), and each polynomial is the interpolant at
the Chebyshev nodes of its interval, solved for exactly and then rounded to doubles. Prints the block between the
GENERATED markers of the special functions in okayscript/okay/math.okay, after the largest error of each fit (measured
on a grid with the rounded coefficients). Python's standard library only; our own code.
  python3 fit_special.py > block.txt
"""
import sys
from decimal import Decimal as D, getcontext
import sys
getcontext().prec = 80
def atan_inv(n):  # arctan(1/n) by its series
    n = D(n); x = 1 / n; x2 = x * x; s = x; t = x; k = 1
    while True:
        t = -t * x2; term = t / (2 * k + 1)
        if abs(term) < D(10) ** -78: break
        s += term; k += 1
    return s
PI = 4 * (4 * atan_inv(5) - atan_inv(239))  # Machin's formula
SQRTPI = PI.sqrt()
def erf_small(x):  # 2/sqrt(pi) * sum (-1)^k x^(2k+1) / (k! (2k+1))
    x = D(x); s = D(0); t = x; k = 0
    while True:
        term = t / (2 * k + 1)
        s += term
        if abs(term) < D(10) ** -78 and k > 5: break
        k += 1; t = -t * x * x / k
    return 2 / SQRTPI * s
def erfc_cf(x, depth):  # Laplace's continued fraction: erfc x = e^(-x^2)/sqrt(pi) / (x + (1/2)/(x + 1/(x + (3/2)/(x + ...))))
    x = D(x); v = x
    for k in range(depth, 0, -1):
        v = x + D(k) / 2 / v
    return 1 / v  # = e^(x^2) sqrt(pi) erfc(x)
def h(x):  # sqrt(pi) x e^(x^2) erfc(x)
    x = D(x)
    if x < 3:
        getcontext().prec = 120
        r = SQRTPI * x * (x * x).exp() * (1 - erf_small(x))
        getcontext().prec = 80
        return +r
    a = erfc_cf(x, 400); b = erfc_cf(x, 800)
    assert abs(a - b) < D(10) ** -40, (x, a - b)
    return x * b
def cos(x):
    x = D(x); t = D(1); s = D(1); k = 0
    while abs(t) > D(10) ** -78:
        k += 2; t = -t * x * x / D(k * (k - 1)); s += t
    return s
def solve(A):
    N = len(A)
    for c in range(N):
        p = max(range(c, N), key=lambda r: abs(A[r][c])); A[c], A[p] = A[p], A[c]
        for r in range(N):
            if r != c:
                m = A[r][c] / A[c][c]
                A[r] = [a - m * b for a, b in zip(A[r], A[c])]
    return [A[i][N] / A[i][i] for i in range(N)]
def fit(f, lo, hi, n, center):
    lo, hi, center = D(lo), D(hi), D(center); N = n + 1
    nodes = [(lo + hi) / 2 + (hi - lo) / 2 * cos(PI * D(2 * i + 1) / D(2 * N)) for i in range(N)]
    A = [[(t - center) ** j for j in range(N)] + [f(t)] for t in nodes]
    return [float(c) for c in solve(A)]
def err(f, cd, lo, hi, center, scale):  # largest |p - f| / scale(t) over a grid, with the double coefficients
    lo, hi, center = D(lo), D(hi), D(center); w = 0
    for i in range(401):
        t = lo + (hi - lo) * i / 400
        v = D(0)
        for c in reversed(cd): v = v * (t - center) + D(c)
        w = max(w, abs(v - f(t)) / scale(t))
    return float(w)
from fractions import Fraction as Fr
def bernoulli(n):  # B_0..B_n (B_1 = -1/2), by the recurrence sum_{k<m} C(m+1,k) B_k = -(m+1) B_m
    B = [Fr(1)]
    from math import comb
    for m in range(1, n + 1):
        B.append(-sum(comb(m + 1, k) * B[k] for k in range(m)) / (m + 1))
    return B
BN = bernoulli(70)
def lgammaD(z, N=40):  # ln Gamma(z), z > 0: Stirling's series at z + N, then the recurrence back
    z = D(z); y = z + N
    s = (y - D("0.5")) * y.ln() - y + (2 * PI).ln() / 2
    for k in range(1, 31):
        b = BN[2 * k]
        s += D(b.numerator) / D(b.denominator) / (2 * k * (2 * k - 1)) / y ** (2 * k - 1)
    for i in range(N):
        s -= (z + i).ln()
    return s
def digammaD(z, N=40):
    z = D(z); y = z + N
    s = y.ln() - 1 / (2 * y)
    for k in range(1, 31):
        b = BN[2 * k]
        s -= D(b.numerator) / D(b.denominator) / (2 * k) / y ** (2 * k)
    for i in range(N):
        s -= 1 / (z + i)
    return s
GAMMA_E = -digammaD(1)
def split(v):  # v as double hi + double lo
    hi = float(v); lo = float(v - D(hi)); return hi, lo

from functools import lru_cache
out = []
def const(name, v): out.append(f"const double {name} = {v!r}")
def table(name, vals):
    lines, line = [], "   "
    for v in vals:
        t = " " + repr(v) + ","
        if len(line) + len(t) > 118: lines.append(line); line = "   "
        line += t
    lines.append(line.rstrip(","))
    out.append(f"const double[{len(vals)}] {name} = [\n" + "\n".join(lines) + "\n]")
rep = []
# erf: Q(z) = erf(sqrt z)/sqrt z - 1 on [0, 0.72], degree 10
Q = lambda z: (erf_small(D(z).sqrt()) / D(z).sqrt() - 1) if z > 0 else 2 / SQRTPI - 1
cq = fit(Q, 0, "0.72", 10, 0); rep.append(("ERF_Q deg 10 abs", err(Q, cq, 0, "0.72", 0, lambda t: D(1))))
table("ERF_Q", cq)
# erfc: h(x) = sqrt(pi) x e^(x^2) erfc(x); on each x interval p(v) = h(c + v) - H0 (H0 = h(c) rounded), degree 15
H = lru_cache(None)(h)
ivals = [("0.5", "0.75", "0.625"), ("0.75", "1", "0.875"), ("1", "1.5", "1.25"), ("1.5", "2.25", "1.875"), ("2.25", "3", "2.625"), ("3", "4", "3.5")]
allc = []; h0s = []
for lo, hi, c in ivals:
    H0 = float(H(D(c))); h0s.append(H0)
    f = lambda t, H0=H0: H(t) - D(H0)
    cd = fit(f, lo, hi, 15, c); allc += cd
    rep.append((f"ERFC_X [{lo},{hi}] deg 15 rel", err(f, cd, lo, hi, c, lambda t: H(t))))
table("ERFC_X", allc); table("ERFC_H0", h0s); table("ERFC_MID", [float(D(c)) for _, _, c in ivals])
hw = lru_cache(None)(lambda w: (H(1 / D(w).sqrt()) - 1) if w > 0 else D(0))
cw = fit(hw, 0, "0.0625", 14, 0); rep.append(("ERFC_W deg 14 rel", err(hw, cw, 0, "0.0625", 0, lambda t: hw(t) + 1)))
table("ERFC_W", cw)
isp = 1 / SQRTPI; a, b = split(isp); const("INV_SQRTPI_HI", a); const("INV_SQRTPI_LO", b)
# lgamma near 1 and 2: lgamma(k + e) = e (C_k + e G_k(e)), |e| <= 1/64
g = GAMMA_E
for k, c0, deg in ((1, -g, 14), (2, 1 - g, 11)):
    G = lambda e, k=k, c0=c0: ((lgammaD(D(k) + D(e)) / D(e) - c0) / D(e)) if abs(D(e)) > D(10) ** -20 else (PI * PI / 6 - (k - 1)) / 2
    cg = fit(G, "-0.125", "0.125", deg, 0)
    rep.append((f"LGAMMA_G{k} deg {deg} abs", err(G, cg, "-0.125", "0.125", 0, lambda t: D(1))))
    a, b = split(c0); const(f"LGAMMA_C{k}_HI", a); const(f"LGAMMA_C{k}_LO", b)
    table(f"LGAMMA_G{k}", cg)
# sin(pi r) and cos(pi u) for |r|, |u| <= 1/4 (Gamma and LogGamma below 0) by their Taylor series in z = r^2 (design note
# 183): sin(pi r) = r (c0 - c1 z + c2 z^2 - z^3 (c3 - c4 z + ...)) with c_k = pi^(2k+1) / (2k+1)!, cos(pi u) = 1 - d1 z +
# d2 z^2 - z^3 (d3 - d4 z + ...) with d_k = pi^(2k) / (2k)!; c1, c2 and d2 as hi + lo (d1 is PI2O2), the rest doubles.
# The terms after z^9 are below 1e-22 of the value at z = 1/16.
from math import factorial
cs = [PI ** (2 * k + 1) / factorial(2 * k + 1) for k in range(10)]
ds = [PI ** (2 * k) / factorial(2 * k) for k in range(10)]
a, b = split(cs[1]); const("SINPI_C1_HI", a); const("SINPI_C1_LO", b)
a, b = split(cs[2]); const("SINPI_C2_HI", a); const("SINPI_C2_LO", b)
a, b = split(ds[2]); const("COSPI_D2_HI", a); const("COSPI_D2_LO", b)
table("SINPI_P", [float(cs[k] if k % 2 == 1 else -cs[k]) for k in range(3, 10)])
table("COSPI_Q", [float(ds[k] if k % 2 == 1 else -ds[k]) for k in range(3, 10)])
a, b = split(PI * PI / 2); const("PI2O2_HI", a); const("PI2O2_LO", b)
# lgamma next to its four zeros below 0, where |Gamma x| = 1 (design note 183): ln |Gamma(z + e)| = e (C + e G(e)) with
# z the zero as hi + lo (found by Newton's method on the reflection formula), C = digamma(z) as hi + lo (by the
# reflection psi(x) = psi(1 - x) - pi cot(pi x)) and G fitted on |e| <= w (smaller next to the pole at -4); an even
# number of nodes, so no node falls on e = 0.
def sinD(x):
    x = D(x); t = x; s = x; k = 1
    while abs(t) > D(10) ** -78:
        t = -t * x * x / D((2 * k) * (2 * k + 1)); s += t; k += 1
    return s
def lgneg(x):
    x = D(x); return PI.ln() - abs(sinD(PI * x)).ln() - lgammaD(1 - x)
def psineg(x):
    x = D(x); return digammaD(1 - x) - PI * cos(PI * x) / sinD(PI * x)
zh, zl, chs, cls, ws, gs = [], [], [], [], [], []
NZ = 18  # coefficients per zero
for start, w in (("-2.4570247382208", "0.015625"), ("-2.7476826467274", "0.015625"), ("-3.1435808883499", "0.015625"),
                 ("-3.9552942848585", "0.00390625")):
    z = D(start)
    for _ in range(12):
        z = z - lgneg(z) / psineg(z)
    c = psineg(z)
    G = lambda e, z=z, c=c: (lgneg(z + D(e)) / D(e) - c) / D(e) if D(e) != 0 else G(D(10) ** -25)
    cg = fit(G, "-" + w, w, NZ - 1, 0)
    rep.append((f"LGAMMA_ZG at {float(z)} deg {NZ - 1} abs", err(G, cg, "-" + w, w, 0, lambda t: D(1))))
    a, b = split(z); zh.append(a); zl.append(b)
    a, b = split(c); chs.append(a); cls.append(b)
    ws.append(float(D(w))); gs += cg
table("LGAMMA_Z_HI", zh); table("LGAMMA_Z_LO", zl); table("LGAMMA_ZC_HI", chs); table("LGAMMA_ZC_LO", cls)
table("LGAMMA_ZW", ws); table("LGAMMA_ZG", gs)
a, b = split((2 * PI).ln() / 2); const("LN_SQRT2PI_HI", a); const("LN_SQRT2PI_LO", b)
a, b = split(PI.ln()); const("LN_PI_HI", a); const("LN_PI_LO", b)
st = [float(Fr(BN[2*k].numerator, BN[2*k].denominator) / (2*k*(2*k-1))) for k in range(2, 9)]
a, b = split(D(1) / 12); const("STIRLING0_HI", a); const("STIRLING0_LO", b)
table("STIRLING", st)
for r in rep: print("// fit:", r[0], f"{r[1]:.2e}", file=sys.stderr)
print("// ---- BEGIN GENERATED by okayscript/native/tests/math/fit_special.py (do not edit by hand)")
print("\n".join(out))
print("// ---- END GENERATED (special functions)")
