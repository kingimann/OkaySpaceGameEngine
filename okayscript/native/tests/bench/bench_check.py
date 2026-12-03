#!/usr/bin/env python3
"""The benchmark check (CLAUDE.md rule 2b; design note section 32.5): the benchmark set does not get slower.

Wall-clock time is too noisy on a shared machine or a CI runner to fail a change on, so this counts executed
instructions, which do not depend on the machine's load:

  - arm64: every benchmark of ../compare, built with `okayscript build --release --target linux-arm64` and run in
    OkayCodegen's AArch64 simulator (build/arm64_run, OKAY_ARM64_STEPS=1); the count is exact and the same everywhere.
  - x64: the same benchmark built for linux-x64 and run under valgrind's callgrind ("I refs"), when valgrind is
    installed; skipped (and said so) when it is not. The programs are static and call the kernel directly, so the count
    is the same from run to run.

Each benchmark runs a smaller size than its timed run (SCALE below: one or two loop bounds lowered, so the check takes
about a minute); the work per iteration, which the compiler decides, is what is measured. The counts are compared with
baseline.txt: a count more than 2% above its baseline fails the check, and every change is printed. A count more than
2% below says the baseline can shrink.

  bench_check.py [--okayscript PATH] [--arm64-run PATH] [--only NAME ...] [--no-x64]
  bench_check.py --update-baseline     rewrite baseline.txt with today's counts. Only in a change whose description says
                                       why (a slower count must be explained there, as with dup_lint's baseline).
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
COMPARE = os.path.join(HERE, "..", "compare")
NATIVE = os.path.join(HERE, "..", "..")
BASELINE = os.path.join(HERE, "baseline.txt")
LIMIT = 1.02  # a count may rise by 2% before the check fails

# The size each benchmark runs at in the check: (text in the benchmark, replacement). Each text must be found exactly
# once, so a benchmark edited without this table fails loudly instead of measuring something else.
SCALE = {
    "crc_bench": [("round < 40;", "round < 2;")],
    "dispatch_bench": [("round < 2000;", "round < 100;"), ("15000000))\n    print(Fold(Step, 15000000))",
                                                          "750000))\n    print(Fold(Step, 750000))")],
    "lexer_bench": [("src.Length() < 2000000", "src.Length() < 100000")],
    "list_bench": [("u64 n = 1000000", "u64 n = 100000")],
    "map_bench": [("u64 n = 1000000", "u64 n = 100000")],
    "matmul_bench": [("rep < 30;", "rep < 2;")],
    "noise_bench": [("j < 1024;", "j < 64;")],
    "particles_bench": [("step < 1500;", "step < 100;")],
    "string_bench": [("i < 200000;", "i < 20000;"), ("i < 300000;", "i < 30000;")],
    "thread_sum": [("u64 n = 200000000", "u64 n = 4000000")],
    "vec3_bench": [("i < 2000000;", "i < 200000;")],
}


def scaled_source(name):
    with open(os.path.join(COMPARE, name + ".okay"), encoding="utf-8") as f:
        text = f.read()
    for old, new in SCALE[name]:
        if text.count(old) != 1:
            sys.exit("bench_check: %s.okay no longer has %r once; update SCALE in %s" % (name, old, __file__))
        text = text.replace(old, new)
    return text


def run(cmd, env=None):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def build(okayscript, src, out, target):
    code, _, err = run([okayscript, "build", "--release", "--target", target, src, "-o", out])
    if code != 0:
        sys.exit("bench_check: okayscript build %s for %s failed:\n%s" % (src, target, err))


def arm64_steps(okayscript, arm64_run, src, work):
    exe = os.path.join(work, "a64")
    build(okayscript, src, exe, "linux-arm64")
    env = dict(os.environ, OKAY_ARM64_STEPS="1")
    code, _, err = run([arm64_run, exe], env)
    m = re.search(r"arm64_run: (\d+) steps", err)
    if code != 0 or not m:
        sys.exit("bench_check: %s did not run in the simulator (exit %d):\n%s" % (src, code, err))
    return int(m.group(1))


def x64_instructions(okayscript, valgrind, src, work):
    exe = os.path.join(work, "x64")
    build(okayscript, src, exe, "linux-x64")
    code, _, err = run([valgrind, "--tool=callgrind", "--callgrind-out-file=/dev/null", exe])
    m = re.search(r"I\s+refs:\s+([\d,]+)", err)
    if code != 0 or not m:
        sys.exit("bench_check: %s did not run under valgrind (exit %d):\n%s" % (src, code, err))
    return int(m.group(1).replace(",", ""))


def read_baseline():
    rows = {}
    if os.path.exists(BASELINE):
        with open(BASELINE, encoding="utf-8") as f:
            for line in f:
                parts = line.split()
                if len(parts) == 3 and not line.startswith("#"):
                    rows[parts[0]] = {"arm64": int(parts[1]), "x64": int(parts[2]) if parts[2] != "-" else None}
    return rows


def write_baseline(rows):
    with open(BASELINE, "w", encoding="utf-8") as f:
        f.write("# The benchmark check's counts (bench_check.py): benchmark, executed AArch64 instructions in our\n")
        f.write("# simulator, executed x86-64 instructions under callgrind (- when not measured). Rewritten only with\n")
        f.write("# --update-baseline, in a change that says why.\n")
        for name in sorted(rows):
            x = rows[name]["x64"]
            f.write("%s %d %s\n" % (name, rows[name]["arm64"], "-" if x is None else str(x)))


def main():
    ap = argparse.ArgumentParser(description="the benchmark check: executed instructions against baseline.txt")
    ap.add_argument("--okayscript", default=os.path.join(NATIVE, "build", "okayscript"))
    ap.add_argument("--arm64-run", default=os.path.join(NATIVE, "build", "arm64_run"))
    ap.add_argument("--only", nargs="*", default=None)
    ap.add_argument("--no-x64", action="store_true", help="skip the callgrind count")
    ap.add_argument("--update-baseline", action="store_true")
    args = ap.parse_args()
    valgrind = None if args.no_x64 else shutil.which("valgrind")
    if valgrind is None and not args.no_x64:
        print("bench_check: valgrind is not installed; x64 counts skipped (arm64 counts only)")
    names = args.only if args.only else sorted(SCALE)
    missing = sorted(set(f[:-5] for f in os.listdir(COMPARE) if f.endswith(".okay")) - set(SCALE))
    if missing:
        sys.exit("bench_check: no check size for %s; add it to SCALE in %s" % (", ".join(missing), __file__))
    base = read_baseline()
    now = {}
    with tempfile.TemporaryDirectory() as work:
        for name in names:
            if name not in SCALE:
                sys.exit("bench_check: no benchmark %s" % name)
            src = os.path.join(work, name + ".okay")
            with open(src, "w", encoding="utf-8") as f:
                f.write(scaled_source(name))
            now[name] = {"arm64": arm64_steps(args.okayscript, args.arm64_run, src, work),
                         "x64": x64_instructions(args.okayscript, valgrind, src, work) if valgrind else None}
    if args.update_baseline:
        rows = dict(base)
        for name, counts in now.items():
            if counts["x64"] is None and name in base:
                counts = dict(counts, x64=base[name]["x64"])  # keep the x64 count when it was not measured
            rows[name] = counts
        write_baseline(rows)
        print("bench_check: baseline.txt rewritten for %d benchmarks; say why in the change" % len(now))
        return 0
    worse = 0
    print("| benchmark | arm64 baseline | arm64 now | change | x64 baseline | x64 now | change |")
    print("|---|---|---|---|---|---|---|")
    for name in names:
        b = base.get(name)
        if b is None:
            print("| %s | (no baseline) | %d | | | %s | |" % (name, now[name]["arm64"], now[name]["x64"] or "-"))
            worse += 1
            continue
        cells = []
        for kind in ("arm64", "x64"):
            old, new = b[kind], now[name][kind]
            if old is None or new is None:
                cells += [str(old) if old is not None else "-", str(new) if new is not None else "-", ""]
                continue
            ratio = new / old
            mark = ""
            if ratio > LIMIT:
                mark = " SLOWER"
                worse += 1
            elif ratio < 1 / LIMIT:
                mark = " (baseline can shrink)"
            cells += [str(old), str(new), "%+.2f%%%s" % ((ratio - 1) * 100, mark)]
        print("| %s | %s |" % (name, " | ".join(cells)))
    if worse:
        print("bench_check: %d count(s) more than %d%% above baseline.txt (or missing): FAIL. Find what made the code "
              "slower; --update-baseline only with the reason in the change." % (worse, round((LIMIT - 1) * 100)))
        return 1
    print("bench_check: no benchmark more than %d%% above its baseline" % round((LIMIT - 1) * 100))
    return 0


if __name__ == "__main__":
    sys.exit(main())
