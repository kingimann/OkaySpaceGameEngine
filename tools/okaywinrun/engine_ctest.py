#!/usr/bin/env python3
"""Runs the engine's Windows unit tests (a MinGW CMake build) under okay-winrun and, when given, under Wine, and
compares them: a developer check of okay-winrun (docs/platform/okay_winrun.md, "Engine unit tests").

Usage: engine_ctest.py BUILD_DIR OKAY_WINRUN [--wine WINE] [--before OLD_OKAY_WINRUN] [--only REGEX] [--skip REGEX]
                      [--from N] [--count N] [--skip-listed TSV] [--keep] [--out FILE]

BUILD_DIR is a MinGW cross build of the engine with OKAY_BUILD_TESTS=ON (see the doc for the cmake line). The test
list comes from its CTestTestfile.cmake files (the test name, the program, its arguments, WORKING_DIRECTORY and
ENVIRONMENT). Programs are built a few at a time (`ninja -j2 TARGET...`), run under okay-winrun, then under Wine (WINEPREFIX from
the environment; use a prefix of your own), and deleted again unless --keep (disk stays small). Absolute Linux paths in
the arguments and the environment get Wine's drive letter (Z:), which both runners read as the Linux path.
Prints one line per test: name, okay-winrun's exit code and time, Wine's exit code, and whether the standard output was
the same (numbers followed by "s" or "ms", timings, are not compared). --before runs each program a third time under
an older okay-winrun (round 7: the build of the branch's starting point), so one run measures a change: two more
columns, its exit code and whether its output is the same as Wine's (or as the new okay-winrun's without --wine).
Written for okay-winrun; our own code.
"""
import argparse
import os
import re
import subprocess
import sys
import time


def cmake_args(text):
    """The arguments of one CMake command call: quoted or bare words."""
    out = []
    for m in re.finditer(r'"((?:[^"\\]|\\.)*)"|([^\s"()]+)', text):
        out.append(m.group(1).replace('\\"', '"').replace("\\\\", "\\") if m.group(1) is not None else m.group(2))
    return out


def read_tests(build):
    tests, props = [], {}
    for dirpath, dirs, files in os.walk(build):
        dirs.sort()  # the same order on every machine
        if "CTestTestfile.cmake" not in files or "_deps" in dirpath:
            continue
        for line in open(os.path.join(dirpath, "CTestTestfile.cmake"), encoding="utf-8", errors="replace"):
            line = line.strip()
            if line.startswith("add_test("):
                a = cmake_args(line[len("add_test("):-1])
                if len(a) >= 2:
                    tests.append({"name": a[0], "cmd": a[1:], "cwd": dirpath, "env": []})
            elif line.startswith("set_tests_properties("):
                a = cmake_args(line[len("set_tests_properties("):-1])
                if "PROPERTIES" in a:
                    k = a.index("PROPERTIES")
                    kv = a[k + 1:]
                    for name in a[:k]:
                        p = props.setdefault(name, {})
                        for i in range(0, len(kv) - 1, 2):
                            p[kv[i]] = kv[i + 1]
    for t in tests:
        p = props.get(t["name"], {})
        if "WORKING_DIRECTORY" in p:
            t["cwd"] = p["WORKING_DIRECTORY"]
        if "ENVIRONMENT" in p:
            t["env"] = [e for e in p["ENVIRONMENT"].split(";") if "=" in e]
        t["disabled"] = p.get("DISABLED", "").upper() in ("ON", "TRUE", "1")
    return tests


def winpath(s):
    return "Z:" + s if s.startswith("/") else s


def normalise(out):
    """What is left out of the comparison: timings, local port numbers (each run gets its own from the system) and the
    temporary folder (Wine's prefix has its own, C:\\users\\NAME\\Temp; okay-winrun's is the Linux one, Z:\\tmp)."""
    out = re.sub(rb"[0-9]+(\.[0-9]+)? ?(ms|s|us)\b", b"T", out)
    out = re.sub(rb"(127\.0\.0\.1|localhost|\[::1\]):[0-9]+", rb"\1:PORT", out)
    out = re.sub(rb"\b(UDP|TCP|port) [0-9]{4,5}\b", rb"\1 PORT", out)
    out = re.sub(rb"(?i)C:[\\/]users[\\/][^\\/\s]+[\\/]Temp", b"TEMP", out)
    out = re.sub(rb"(?i)Z:[\\/]tmp", b"TEMP", out)
    return out


def run(runner, t, timeout):
    env = dict(os.environ)
    env.pop("TMPDIR", None)
    env["WINEDEBUG"] = "-all"
    for e in t["env"]:
        k, v = e.split("=", 1)
        env[k] = winpath(v)
    cmd = runner + [t["cmd"][0]] + [winpath(a) for a in t["cmd"][1:]]
    start = time.time()
    try:
        p = subprocess.run(cmd, cwd=t["cwd"], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=timeout)
        rc, out, err = p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired as e:
        rc, out, err = "timeout", e.stdout or b"", e.stderr or b""
    return rc, time.time() - start, out, err


def recompare(a):
    """Rewrites --out's "same output" column from the outputs saved in --logs (after a change to normalise())."""
    lines = []
    for line in open(a.out, encoding="utf-8"):
        f = line.rstrip("\n").split("\t")
        own, wine = (os.path.join(a.logs, f[0] + x) for x in (".own.out", ".wine.out"))
        if len(f) >= 5 and f[4] and os.path.exists(own) and os.path.exists(wine):
            o, w = (open(x, "rb").read().split(b"\n--- stderr ---\n")[0] for x in (own, wine))
            f[4] = "same output" if normalise(o) == normalise(w) else "output differs"
        lines.append("\t".join(f))
    open(a.out, "w").write("\n".join(lines) + "\n")
    return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("build")
    ap.add_argument("winrun")
    ap.add_argument("--wine")
    ap.add_argument("--before", help="an older okay-winrun to run each program under too")
    ap.add_argument("--only")
    ap.add_argument("--skip")
    ap.add_argument("--from", dest="first", type=int, default=1, help="start at the N-th test of the list (1 = the first)")
    ap.add_argument("--skip-listed", help="leave out the tests named in the first column of this file (an earlier .tsv)")
    ap.add_argument("--count", type=int, default=0, help="run at most N tests (0 = all)")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--timeout", type=int, default=300)
    ap.add_argument("--out", default="engine_ctest.tsv")
    ap.add_argument("--logs", default="engine_ctest_logs")
    ap.add_argument("--batch", type=int, default=8, help="programs built by one ninja call")
    ap.add_argument("--recompare", action="store_true", help="only compare the saved outputs in --logs again for the tests in --out")
    ap.add_argument("--min-free-gb", type=int, default=3, help="stop when the disk has less free")
    a = ap.parse_args()
    a.build = os.path.abspath(a.build)
    if a.recompare:
        return recompare(a)
    tests = [t for t in read_tests(a.build) if t["cmd"][0].endswith(".exe") and not t["disabled"]]
    if a.only:
        tests = [t for t in tests if re.search(a.only, t["name"])]
    if a.skip:
        tests = [t for t in tests if not re.search(a.skip, t["name"])]
    if a.skip_listed:
        done = {line.split("\t")[0].strip() for line in open(a.skip_listed, encoding="utf-8") if line.strip()}
        tests = [t for t in tests if t["name"] not in done]
    tests = tests[max(a.first, 1) - 1:]
    if a.count > 0:
        tests = tests[:a.count]
    os.makedirs(a.logs, exist_ok=True)
    by_exe = {}
    for t in tests:
        by_exe.setdefault(t["cmd"][0], []).append(t)
    out = open(a.out, "a")
    counts = {}
    exes = list(by_exe)
    for start in range(0, len(exes), a.batch):
        batch = exes[start:start + a.batch]
        st = os.statvfs(a.build)
        if st.f_bavail * st.f_frsize < a.min_free_gb * (1 << 30):
            print("stopping: less than %d GB free on the disk" % a.min_free_gb, flush=True)
            break
        targets = [os.path.basename(e)[:-4] for e in batch]
        b = subprocess.run(["ninja", "-C", a.build, "-k", "0", "-j2"] + targets, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        for exe in batch:
            for t in by_exe[exe]:
                if not os.path.exists(exe):
                    open(os.path.join(a.logs, t["name"] + ".build.log"), "wb").write(b.stdout)
                    res = "build-failed"
                    line = "%s\tbuild failed\t\t\t" % t["name"]
                else:
                    rc, secs, o, e = run([a.winrun], t, a.timeout)
                    open(os.path.join(a.logs, t["name"] + ".own.out"), "wb").write(o + b"\n--- stderr ---\n" + e)
                    wrc, same = "", ""
                    if a.wine:
                        wrc, _, wo, we = run([a.wine], t, a.timeout)
                        open(os.path.join(a.logs, t["name"] + ".wine.out"), "wb").write(wo + b"\n--- stderr ---\n" + we)
                        same = "same output" if normalise(o) == normalise(wo) else "output differs"
                    res = "pass" if rc == 0 else "fail"
                    if a.wine and wrc != 0 and rc == 0:
                        res = "pass (Wine fails)"
                    elif a.wine and rc != 0 and wrc != 0:
                        res = "fail (Wine fails too)"
                    line = "%s\t%s\t%.1f\t%s\t%s" % (t["name"], rc, secs, wrc, same)
                    if a.before:
                        brc, _, bo, be = run([a.before], t, a.timeout)
                        open(os.path.join(a.logs, t["name"] + ".before.out"), "wb").write(bo + b"\n--- stderr ---\n" + be)
                        ref = wo if a.wine else o
                        line += "\t%s\t%s" % (brc, "same output" if normalise(bo) == normalise(ref) else "output differs")
                counts[res] = counts.get(res, 0) + 1
                print(line, flush=True)
                out.write(line + "\n")
                out.flush()
            if not a.keep and os.path.exists(exe):
                os.remove(exe)
    print("; ".join("%s: %d" % kv for kv in sorted(counts.items())))


if __name__ == "__main__":
    sys.exit(main())
