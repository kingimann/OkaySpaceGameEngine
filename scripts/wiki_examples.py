#!/usr/bin/env python3
"""Compile and run every OkayScript example in the wiki source (docs/wiki/okayscript/*.md) with the real compiler.

Owner rule (2026-12-04): every documented code example is compiled and tested with the actual OkayScript compiler.
Every fenced block whose language is `okayscript` must say what it is, in its info string:

  ```okayscript run            built with `okayscript build` and run; its standard output must equal the ```output
                               block that follows it (an empty program output needs an empty ```output block)
  ```okayscript run exit=3     the same, and the exit code must be 3 (default 0)
  ```okayscript run flags=--release
                               extra `okayscript build` options (space-separated after flags=, use commas: flags=--release,--no-opt)
  ```okayscript check          must compile (`okayscript check`), not run
  ```okayscript check target=windows-x64
                               checked for another target
  ```okayscript error=OS2049   must be refused, and the first error line must carry that code
  ```okayscript warning=OS3001 must compile (`okayscript check`, exit code 0) and print a warning with that code
  ```okayscript panic          built and run; must stop with a panic (exit code 70); an ```output block after it, if
                               there, is compared with standard output
  ```okayscript obj            built as an object file for C/C++ to link (`okayscript build --emit obj`); must compile
                               (an `extern "C"` program is refused in an executable, so its examples use this mode)
  ```okayscript vm             the script VM (`okayscript script file.okay`, the engine's scripting mode); compared with the
                               ```output block that follows
  ```okayscript file=geo.okay  not compiled alone: saved as geo.okay beside the next run/check/error/panic block of the
                               same page (a module that block imports)

Grammar and pseudo-code use ```text blocks, never ```okayscript.

An example that is meant to compile (run, check, obj, panic) must also compile without a warning (codes OS3xxx): the
wiki does not teach code the compiler warns about. Only a warning=CODE block may warn.

  wiki_examples.py [--okayscript PATH] [--page NAME] [--list] [-v]

Exit code 0 when every example gives what the page says, 1 otherwise, 2 on usage problems.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WIKI = os.path.join(ROOT, "docs", "wiki", "okayscript")
DEFAULT_OK = os.path.join(ROOT, "okayscript", "native", "build", "okayscript")
FENCE = re.compile(r"^```(\S*)[ \t]*(.*)$")
MODES = ("run", "check", "panic", "vm", "obj")


class Block:
    def __init__(self, page, line, lang, info, body):
        self.page, self.line, self.lang, self.body = page, line, lang, body
        self.opts = {}
        self.words = []
        for w in info.split():
            if "=" in w:
                k, v = w.split("=", 1)
                self.opts[k] = v
            else:
                self.words.append(w)
        self.expected = None  # the ```output block that follows, if any

    def where(self):
        return f"{os.path.relpath(self.page, ROOT)}:{self.line}"

    def mode(self):
        if "file" in self.opts:
            return "file"
        if "error" in self.opts:
            return "error"
        if "warning" in self.opts:
            return "warning"
        for m in MODES:
            if m in self.words:
                return m
        return None


def read_blocks(path):
    blocks, lines = [], open(path, encoding="utf-8").read().split("\n")
    i = 0
    while i < len(lines):
        m = FENCE.match(lines[i])
        if m and m.group(1):
            start, lang, info = i + 1, m.group(1), m.group(2)
            body = []
            i += 1
            while i < len(lines) and not lines[i].startswith("```"):
                body.append(lines[i])
                i += 1
            blocks.append(Block(path, start, lang, info, "\n".join(body) + "\n" if body else ""))
        i += 1
    # attach each ```output block to the okayscript block right before it
    out = []
    for b in blocks:
        if b.lang == "output" and out and out[-1].lang == "okayscript" and out[-1].expected is None:
            out[-1].expected = b.body
            continue
        out.append(b)
    return out


def run(cmd, cwd, timeout=60):
    try:
        p = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, timeout=timeout)
        return p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired:
        return 124, "", "timed out"


def warned(err):
    """The first warning line of the compiler's standard error, or ""."""
    for line in err.split("\n"):
        if re.search(r": warning OS3\d+: ", line):
            return line
    return ""


def check_block(ok, b, files, verbose):
    """Returns None when the block gives what the page says, else a problem text."""
    mode = b.mode()
    work = tempfile.mkdtemp(prefix="okwiki_")
    try:
        for name, text in files.items():
            with open(os.path.join(work, name), "w", encoding="utf-8") as f:
                f.write(text)
        src = os.path.join(work, "main.okay")
        with open(src, "w", encoding="utf-8") as f:
            f.write(b.body)
        flags = [x for x in b.opts.get("flags", "").replace(",", " ").split() if x]
        target = ["--target", b.opts["target"]] if "target" in b.opts else []
        env_dir = os.path.join(work, "testdir")
        os.makedirs(env_dir)
        os.environ["OKAY_TEST_DIR"] = env_dir
        if mode == "vm":
            code, out, err = run([ok, "script", src], work)
            if code != int(b.opts.get("exit", "0")):
                return f"VM exit {code} (want {b.opts.get('exit', '0')}): {err.strip()[:300]}"
            if b.expected is None:
                return "a vm block needs an ```output block after it"
            if out != b.expected:
                return f"VM output differs:\n--- want\n{b.expected}--- got\n{out}"
            return None
        if mode == "obj":
            code, out, err = run([ok, "build", src, "--emit", "obj", "-o", os.path.join(work, "main.o")] + target + flags,
                                 work, timeout=180)
            if code == 0 and warned(err):
                return f"compiles with a warning: {warned(err)[:300]}"
            return None if code == 0 else f"does not build as an object (exit {code}): {err.strip()[:400]}"
        if mode == "check":
            code, out, err = run([ok, "check", src] + target + flags, work)
            if code == 0 and warned(err):
                return f"compiles with a warning: {warned(err)[:300]}"
            return None if code == 0 else f"does not compile (exit {code}): {err.strip()[:400]}"
        if mode == "warning":
            want = b.opts["warning"]
            code, out, err = run([ok, "check", src] + target + flags, work)
            if code != 0:
                return f"does not compile (exit {code}): {err.strip()[:400]}"
            if f": warning {want}: " not in err:
                return f"no warning {want}: {err.strip()[:300] or 'nothing printed'}"
            return None
        if mode == "error":
            want = b.opts["error"]
            code, out, err = run([ok, "check", src] + target + flags, work)
            first = err.strip().split("\n")[0] if err.strip() else ""
            if code == 0:
                return f"compiles, but the page says it is refused with {want}"
            if want not in first:
                return f"refused with a different error (want {want}): {first[:300]}"
            return None
        exe = os.path.join(work, "prog")
        code, out, err = run([ok, "build", src, "-o", exe] + target + flags, work, timeout=180)
        if code != 0:
            return f"does not build (exit {code}): {err.strip()[:400]}"
        if warned(err):
            return f"compiles with a warning: {warned(err)[:300]}"
        code, out, err = run([exe], work)
        if mode == "panic":
            if code != 70:
                return f"exit {code}, the page says it panics (exit 70)"
        else:
            want_code = int(b.opts.get("exit", "0"))
            if code != want_code:
                return f"exit {code} (want {want_code}); stderr: {err.strip()[:300]}"
            if b.expected is None:
                return "a run block needs an ```output block after it"
        if b.expected is not None and out != b.expected:
            return f"output differs:\n--- want\n{b.expected}--- got\n{out}"
        return None
    finally:
        shutil.rmtree(work, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--okayscript", default=os.environ.get("OKAYSCRIPT", DEFAULT_OK))
    ap.add_argument("--page", help="only this page (file name, with or without .md)")
    ap.add_argument("--list", action="store_true", help="list the examples, do not run them")
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    if not os.path.isdir(WIKI):
        print(f"wiki_examples: no {WIKI}")
        return 2
    pages = sorted(f for f in os.listdir(WIKI) if f.endswith(".md"))
    if a.page:
        want = a.page if a.page.endswith(".md") else a.page + ".md"
        pages = [p for p in pages if p == want]
        if not pages:
            print(f"wiki_examples: no page {want}")
            return 2
    if not a.list and not os.access(a.okayscript, os.X_OK):
        print(f"wiki_examples: no compiler at {a.okayscript} (bash okayscript/native/build.sh)")
        return 2
    total = bad = 0
    for page in pages:
        path = os.path.join(WIKI, page)
        files = {}
        for b in read_blocks(path):
            if b.lang != "okayscript":
                continue
            mode = b.mode()
            if mode is None:
                print(f"FAIL {b.where()}: an okayscript block must say run, check, obj, error=CODE, warning=CODE, panic, vm or file=NAME")
                bad += 1
                total += 1
                continue
            if mode == "file":
                files[b.opts["file"]] = b.body
                continue
            total += 1
            if a.list:
                print(f"{b.where()}: {mode}")
                continue
            problem = check_block(a.okayscript, b, files, a.v)
            files = {}
            if problem:
                bad += 1
                print(f"FAIL {b.where()} ({mode}): {problem}")
            elif a.v:
                print(f"ok   {b.where()} ({mode})")
    if not a.list:
        print(f"wiki_examples: {total - bad} of {total} examples give what the pages say" + ("" if not bad else f", {bad} do not"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
