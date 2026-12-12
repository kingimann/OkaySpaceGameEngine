#!/usr/bin/env python3
"""The benchmark check (CLAUDE.md rule 2b; design note section 32.5): the benchmark set does not get slower.

Wall-clock time is too noisy on a shared machine or a CI runner to fail a change on, so this counts executed
instructions, which do not depend on the machine's load:

  - arm64: every benchmark of ../compare, built with `okayscript build --release --target linux-arm64` and run in
    OkayCodegen's AArch64 simulator (build/arm64_run, OKAY_ARM64_STEPS=1); the count is exact and the same everywhere.
  - x64: the same benchmark built for linux-x64 and run by count_insns (count_insns.cpp, ours: the CPU's
    retired-instructions counter, user space only, from the program's execve on, through perf_event_open). The
    programs are static and call the kernel directly, so the count is the program's own work; the hardware may add a
    few instructions from run to run, so the smallest of X64_RUNS runs is taken. Where the counter cannot be opened
    (perf_event_paranoid above 2, a virtual machine or runner without it) the x64 part prints "skipped: no hardware
    counter" and the check rests on the arm64 count, which is the main gate. A missing counter never fails the check.

Each benchmark runs a smaller size than its timed run (SCALE below: one or two loop bounds lowered, so the check takes
about a minute); the work per iteration, which the compiler decides, is what is measured. The counts are compared with
baseline.txt: a count more than 2% above its baseline (X64_LIMIT for the hardware count) fails the check, and every
change is printed. A count more than 2% below says the baseline can shrink.

  bench_check.py [--okayscript PATH] [--arm64-run PATH] [--count-insns PATH] [--only NAME ...] [--no-x64]
  bench_check.py --update-baseline     rewrite baseline.txt with today's counts. Only in a change whose description says
                                       why (a slower count must be explained there, as with dup_lint's baseline).
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
COMPARE = os.path.join(HERE, "..", "compare")
NATIVE = os.path.join(HERE, "..", "..")
BASELINE = os.path.join(HERE, "baseline.txt")
LIMIT = 1.02  # an arm64 (simulator) count may rise by 2% before the check fails
X64_LIMIT = 1.02  # the same for the hardware count (not yet measured for drift on a machine with the counter: 32.5)
X64_RUNS = 3  # the hardware count is the smallest of this many runs
NO_COUNTER = "skipped: no hardware counter"

# The size each benchmark runs at in the check: (text in the benchmark, replacement). Each text must be found exactly
# once, so a benchmark edited without this table fails loudly instead of measuring something else.
SCALE = {
    "crc_bench": [("round < 40;", "round < 2;")],
    "derive_bench": [("unsigned long n = 400000", "unsigned long n = 40000")],
    "dispatch_bench": [("round < 2000;", "round < 100;"), ("15000000))\n    print(Fold(Step, 15000000))",
                                                          "750000))\n    print(Fold(Step, 750000))")],
    "float_bench": [("round < 40;", "round < 2;")],
    "json_bench": [("round < 30;", "round < 2;")],
    "json_typed_bench": [("round < 30;", "round < 2;")],
    "lexer_bench": [("src.Length() < 2000000", "src.Length() < 100000")],
    "list_bench": [("unsigned long n = 1000000", "unsigned long n = 100000")],
    "map_bench": [("unsigned long n = 1000000", "unsigned long n = 100000")],
    "matmul_bench": [("rep < 30;", "rep < 2;")],
    "noise_bench": [("j < 1024;", "j < 64;")],
    "particles_bench": [("step < 1500;", "step < 100;")],
    "query_bench": [("unsigned long n = 10000000", "unsigned long n = 1000000"), ("round < 5;", "round < 1;")],
    "raster_bench": [("round < 60;", "round < 1;"), ("t < 20000;", "t < 2000;")],
    "scene_bench": [("unsigned long n = 100000", "unsigned long n = 10000")],
    "string_bench": [("i < 200000;", "i < 20000;"), ("i < 300000;", "i < 30000;")],
    "text_bench": [("round < 20;", "round < 2;"), ("i < 20000;", "i < 2000;")],
    "thread_sum": [("unsigned long n = 200000000", "unsigned long n = 4000000")],
    "thread_scope_bench": [("for round in 0..3000 as unsigned long", "for round in 0..60 as unsigned long")],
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


def x64_instructions(okayscript, count_insns, src, work):
    """The smallest user-space instruction count of X64_RUNS runs, or None when there is no hardware counter."""
    exe = os.path.join(work, "x64")
    build(okayscript, src, exe, "linux-x64")
    best = None
    for _ in range(X64_RUNS):
        code, _, err = run([count_insns, exe])
        if "no hardware counter" in err:
            return None
        m = re.search(r"count_insns: (\d+) instructions", err)
        if code != 0 or not m:
            sys.exit("bench_check: %s did not run under count_insns (exit %d):\n%s" % (src, code, err))
        n = int(m.group(1))
        best = n if best is None or n < best else best
    return best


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
        f.write("# simulator, x86-64 user-space instructions from the CPU's counter (count_insns; - when not measured).\n")
        f.write("# Rewritten only with --update-baseline, in a change that says why.\n")
        for name in sorted(rows):
            x = rows[name]["x64"]
            f.write("%s %d %s\n" % (name, rows[name]["arm64"], "-" if x is None else str(x)))


def main():
    ap = argparse.ArgumentParser(description="the benchmark check: executed instructions against baseline.txt")
    ap.add_argument("--okayscript", default=os.path.join(NATIVE, "build", "okayscript"))
    ap.add_argument("--arm64-run", default=os.path.join(NATIVE, "build", "arm64_run"))
    ap.add_argument("--count-insns", default=os.path.join(NATIVE, "build", "count_insns"))
    ap.add_argument("--only", nargs="*", default=None)
    ap.add_argument("--no-x64", action="store_true", help="skip the hardware count")
    ap.add_argument("--update-baseline", action="store_true")
    args = ap.parse_args()
    x64 = not args.no_x64
    if x64 and not os.access(args.count_insns, os.X_OK):
        print("bench_check: x64 %s (%s not built); arm64 counts only" % (NO_COUNTER, args.count_insns))
        x64 = False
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
            counted = x64_instructions(args.okayscript, args.count_insns, src, work) if x64 else None
            if x64 and counted is None:
                print("bench_check: x64 %s (perf_event_open refused); arm64 counts only" % NO_COUNTER)
                x64 = False
            now[name] = {"arm64": arm64_steps(args.okayscript, args.arm64_run, src, work), "x64": counted}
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
            limit = LIMIT if kind == "arm64" else X64_LIMIT
            mark = ""
            if ratio > limit:
                mark = " SLOWER"
                worse += 1
            elif ratio < 1 / limit:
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
