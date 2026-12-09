#!/usr/bin/env python3
"""Compile time and memory of `okayscript build` on programs that once blew up (design note 115).

  run_compile_time.py <okayscript>

For each stress program (written by gen_stress.py next to this file) it builds the program without optimizing
(--no-opt, the reference size) and with -O and --release, runs each and checks the printed number, and checks:
  - each build finishes within TIME_LIMIT seconds,
  - the peak memory of the compiler stays under MEMORY_LIMIT_MB,
  - an optimized program is at most SIZE_FACTOR times the size of the --no-opt one.
Before the inlining budget (OkayCodegen opt/inline.cpp), the 2,000-function chain took 12.5 s here (354 s in the audit
of main 2877ea1ca), 925 MB and made a 12.3 MB program from a 0.6 MB unoptimized one: it fails the memory and size
checks. The limits leave room for a busy shared machine (the builds take under 3 s each today).
Our own test; it runs only the compiler under test.
"""
import os
import subprocess
import sys
import tempfile
import time

TIME_LIMIT = 30.0
MEMORY_LIMIT_MB = 300
SIZE_FACTOR = 3.0
PROGRAMS = [("chain", 2000), ("fanout", 300)]


def build(okay, src, out, flags):
    """Builds src; returns (seconds, peak memory in MB of this child, size in bytes)."""
    start = time.monotonic()
    # ru_maxrss of RUSAGE_CHILDREN is the largest child so far, so a small helper process that runs one build measures
    # that build by itself
    helper = ("import resource,subprocess,sys;"
              "r=subprocess.run(sys.argv[1:]);"
              "print(resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss);"
              "sys.exit(r.returncode)")
    r = subprocess.run([sys.executable, "-I", "-c", helper, okay, "build"] + flags + [src, "-o", out],
                       capture_output=True, text=True)
    seconds = time.monotonic() - start
    if r.returncode != 0:
        raise RuntimeError(f"build {' '.join(flags)} {src} failed ({r.returncode}): {r.stderr.strip()[:400]}")
    peak_kb = int(r.stdout.strip().splitlines()[-1])
    return seconds, peak_kb / 1024.0, os.path.getsize(out)


def main():
    if len(sys.argv) != 2:
        sys.stderr.write(__doc__)
        return 64
    okay = os.path.abspath(sys.argv[1])
    here = os.path.dirname(os.path.abspath(__file__))
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for kind, n in PROGRAMS:
            src = os.path.join(tmp, f"{kind}{n}.okay")
            g = subprocess.run([sys.executable, "-I", os.path.join(here, "gen_stress.py"), kind, str(n), src],
                               capture_output=True, text=True, check=True)
            expect = g.stdout.strip()
            sizes = {}
            for flags in (["--no-opt"], ["-O"], ["--release"]):
                exe = os.path.join(tmp, f"{kind}{''.join(flags)}")
                name = f"{kind}{n} {' '.join(flags)}"
                try:
                    seconds, peak, size = build(okay, src, exe, flags)
                except RuntimeError as e:
                    print(f"FAIL {name}: {e}")
                    failed += 1
                    continue
                sizes[flags[0]] = size
                run = subprocess.run([exe], capture_output=True, text=True)
                problems = []
                if run.returncode != 0 or run.stdout.strip() != expect:
                    problems.append(f"printed {run.stdout.strip()!r} (exit {run.returncode}), expected {expect}")
                if seconds > TIME_LIMIT:
                    problems.append(f"{seconds:.1f} s > {TIME_LIMIT} s")
                if peak > MEMORY_LIMIT_MB:
                    problems.append(f"{peak:.0f} MB > {MEMORY_LIMIT_MB} MB")
                if flags[0] != "--no-opt" and "--no-opt" in sizes and size > SIZE_FACTOR * sizes["--no-opt"]:
                    problems.append(f"{size} bytes > {SIZE_FACTOR} x the --no-opt build ({sizes['--no-opt']})")
                status = "FAIL" if problems else "PASS"
                failed += 1 if problems else 0
                print(f"{status} {name}: {seconds:.2f} s, {peak:.0f} MB, {size} bytes" +
                      (" (" + "; ".join(problems) + ")" if problems else ""))
    print(f"compile_time: {'FAIL' if failed else 'PASS'} ({failed} failed)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
