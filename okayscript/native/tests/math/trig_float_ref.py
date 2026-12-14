#!/usr/bin/env python3
"""Correctly rounded float (binary32) sin, cos and tan, for okay.math's float trigonometry tests.

Written from the definitions: pi from Machin's formula (pi/4 = 4 atan(1/5) - atan(1/239)), the argument reduced modulo
2 pi with enough digits that even the largest float (about 3.4e38) keeps over 80 good digits, then the Taylor series of
sin and cos summed in Python's decimal arithmetic at 150 digits. The result is rounded to the nearest float by
comparing exact decimal distances to the two candidate floats (ties to the even significand), so no double rounding
can creep in. Our own code; no C library function is used for a reference value.

  trig_float_ref.py --table          prints okayscript/native/tests/run/math_trig_float.okay's table (argument and
                                     the three results as float bits) for its fixed list of arguments
  trig_float_ref.py --check FILE     FILE holds lines "<which> <x bits> <okay.math result bits>" (which: 0 sin, 1 cos,
                                     2 tan), as tests/math/trig_float_scan.okay prints them; checks each one and
                                     prints how many are right
"""
import struct
import sys
from decimal import Decimal, getcontext, ROUND_HALF_EVEN

getcontext().prec = 150


def _arctan_inv(n):
    x = Decimal(1) / n
    x2 = x * x
    term = x
    total = x
    k = 1
    eps = Decimal(10) ** -(getcontext().prec + 5)
    while True:
        term = -term * x2
        k += 2
        t = term / k
        if abs(t) < eps:
            return total
        total += t


PI = 4 * (4 * _arctan_inv(5) - _arctan_inv(239))
TWO_PI = 2 * PI


def f32(bits):
    return struct.unpack('<f', struct.pack('<I', bits))[0]


def bits32(v):
    return struct.unpack('<I', struct.pack('<f', v))[0]


def sin_cos(x):
    """sin and cos of the Decimal x."""
    r = x % TWO_PI  # Decimal % keeps the sign of x; sin and cos are periodic either way
    r2 = r * r
    eps = Decimal(10) ** -(getcontext().prec + 5)
    s = Decimal(0)
    t = r
    k = 1
    while abs(t) > eps:
        s += t
        t = -t * r2 / ((k + 1) * (k + 2))
        k += 2
    c = Decimal(0)
    t = Decimal(1)
    k = 0
    while abs(t) > eps:
        c += t
        t = -t * r2 / ((k + 1) * (k + 2))
        k += 2
    return s, c


def nearest_float_bits(v):
    """The bits of the float nearest the Decimal v (ties to even). |v| is well inside the float range here."""
    if v == 0:
        return 0
    approx = float(v)
    try:
        b = bits32(approx)
    except OverflowError:
        b = 0x7F7FFFFF if v > 0 else 0xFF7FFFFF
    best = None
    for cand in (b - 2, b - 1, b, b + 1, b + 2):
        if cand < 0 or (cand & 0x7F800000) == 0x7F800000:
            continue
        fv = f32(cand)
        if fv != fv:
            continue
        d = abs(Decimal(fv) - v)
        key = (d, cand & 1)  # equal distance: the even significand wins
        if best is None or key < best[0]:
            best = (key, cand)
    return best[1]


def reference(which, xbits):
    x = f32(xbits)
    if x != x or x in (float('inf'), float('-inf')):
        return 0x7FC00000
    if x == 0.0:
        return 0x3F800000 if which == 1 else xbits  # sin and tan of -0 are -0
    s, c = sin_cos(Decimal(x))
    v = s if which == 0 else (c if which == 1 else s / c)
    return nearest_float_bits(v)


# The table's arguments: the nine floats where the old float sine missed (seen through the clip port), edge cases,
# and a spread of magnitudes.
FIXED = [0x43420B90, 0x4594E8CA, 0x46140EF4, 0x441ED70D, 0x45B4DC7E, 0x45F8CC66, 0x45953F27, 0x4685184D, 0x448791D5,
         0x00000001, 0x80000001, 0x007FFFFF, 0x00800000, 0x0C000000, 0x32000000, 0x39800000, 0x3A000000,
         0x3F490FDB, 0x3F490FDA, 0x3FC90FDB, 0x40490FDB, 0x40C90FDB, 0x3F800000, 0xBF800000, 0x48800000,
         0x49000000, 0x4B000000, 0x5A000000, 0x7F7FFFFF, 0xFF7FFFFF, 0x7E000000, 0x5F800000, 0x4F000000]


def table_args():
    args = list(FIXED)
    # a deterministic spread: every 2^22nd positive float pattern from 2^-30 up, both signs (xorshift for the low bits)
    s = 0x9E3779B9
    for e in range(97, 255):
        for _ in range(3):
            s ^= (s << 13) & 0xFFFFFFFF
            s ^= s >> 17
            s ^= (s << 5) & 0xFFFFFFFF
            b = (e << 23) | (s & 0x7FFFFF)
            args.append(b | (0x80000000 if s & 0x80000000 else 0))
    return args


def main():
    if len(sys.argv) >= 2 and sys.argv[1] == '--table':
        for b in table_args():
            print('    0x%08X, 0x%08X, 0x%08X, 0x%08X,' % (b, reference(0, b), reference(1, b), reference(2, b)))
        return 0
    if len(sys.argv) >= 3 and sys.argv[1] == '--check':
        right = wrong = 0
        with open(sys.argv[2]) as fh:
            for line in fh:
                parts = line.split()
                if len(parts) != 3:
                    continue
                which, xb, got = int(parts[0]), int(parts[1], 0), int(parts[2], 0)
                want = reference(which, xb)
                if want == got:
                    right += 1
                else:
                    wrong += 1
                    print('wrong: %s of %08x (%r): okay.math %08x, correctly rounded %08x'
                          % (('sin', 'cos', 'tan')[which], xb, f32(xb), got, want))
        print('checked %d: %d right, %d wrong' % (right + wrong, right, wrong))
        return 1 if wrong else 0
    print(__doc__)
    return 64


if __name__ == '__main__':
    sys.exit(main())
