#!/usr/bin/env python3
"""Writes the compile-time stress programs of tests/compile_time/run_compile_time.sh (design note 115).

  gen_stress.py chain N OUT.okay    N functions, each calling the next (f0 -> f1 -> ... -> fN-1), 7 lines each: every
                                    callee is small enough to inline, so repeated inlining passes once grew the code
                                    without a total bound (audit O-5: 2,000 deep took 354 s and 1.1 GB with --release)
  gen_stress.py fanout N OUT.okay   one function calling N small functions, and each of those called from 4 places

Each program prints one number, worked out here in Python, so the test also checks the code is still right.
"""
import sys

M = 1000003


def chain(n):
    lines = ["module stress_chain", ""]
    # f(i) for i < n-1: (f(i+1)(x+1) * 3 + i) % M; the last returns x % M
    for i in range(n):
        lines.append(f"function f{i}(long x) -> long {{")
        if i + 1 < n:
            lines.append(f"    long y = f{i + 1}(x + 1)")
            lines.append(f"    // small enough that every caller inlines it")
            lines.append(f"    return y + {i % 10}")
        else:
            lines.append(f"    long y = x % {M}")
            lines.append(f"    if (y < 0) {{ y = -y }}")
            lines.append("    return y")
        lines.append("}")
        lines.append("")
        lines.append("")
    lines.append("function main() {")
    lines.append("    print(f0(7))")
    lines.append("}")
    # the expected value
    v = (7 + n - 1) % M
    for i in range(n - 2, -1, -1):
        v = v + i % 10
    return "\n".join(lines) + "\n", v


def fanout(n):
    lines = ["module stress_fanout", ""]
    for i in range(n):
        lines.append(f"function g{i}(long x) -> long {{")
        lines.append(f"    long y = x * {i % 7 + 2} + {i}")
        lines.append(f"    if (y > {M}) {{ y = y % {M} }}")
        lines.append("    return y")
        lines.append("}")
        lines.append("")
    # four callers each calling every g once
    for c in range(4):
        lines.append(f"function h{c}(long x) -> long {{")
        lines.append("    long s = x")
        for i in range(n):
            lines.append(f"    s = (s + g{i}(s + {c})) % {M}")
        lines.append("    return s")
        lines.append("}")
        lines.append("")
    lines.append("function main() {")
    lines.append("    long s = 1")
    for c in range(4):
        lines.append(f"    s = h{c}(s)")
    lines.append("    print(s)")
    lines.append("}")

    def g(i, x):
        y = x * (i % 7 + 2) + i
        if y > M:
            y %= M
        return y

    s = 1
    for c in range(4):
        t = s
        for i in range(n):
            t = (t + g(i, t + c)) % M
        s = t
    return "\n".join(lines) + "\n", s


def main():
    if len(sys.argv) != 4 or sys.argv[1] not in ("chain", "fanout"):
        sys.stderr.write(__doc__)
        return 64
    kind, n, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    text, expect = (chain if kind == "chain" else fanout)(n)
    with open(out, "w") as f:
        f.write(text)
    print(expect)
    return 0


if __name__ == "__main__":
    sys.exit(main())
