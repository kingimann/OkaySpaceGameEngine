#!/usr/bin/env python3
"""`okayscript migrate` (okayscript/src/Migrate.cpp) against scripts/okayscript_migrate_types.py, and the command's safety.

  test_okayscript_migrate_cmd.py <okayscript>             the checks below
  test_okayscript_migrate_cmd.py <okayscript> --history [REV]   also every .okay and scene file of the repository at
                                                          REV (default: the last commit before the 2026-12-04 type
                                                          names), through both tools (needs the git history)

1. The same rules: every input of the script's own self-test (read from its source, so the cases are not copied) and
   every file of the shipped old-format example (examples/okayscript_old_project) is converted by the script and by
   `okayscript migrate --convert`; the results must be equal, byte for byte.
2. The command on a copy of the example project: the dry run writes nothing; --apply makes a backup that holds the old
   files exactly, writes the files the dry run listed, and a second run finds nothing to upgrade (idempotent); --check
   exits 1 before and 0 after.
3. Refusals: a file that is not UTF-8, a string that is never closed, mixed line ends: exit 3 and nothing written.
4. "\\r\\n" files keep their line ends.
5. With the okayscript that has the native compiler, step 9 (visibility): the project after --apply is what the script
   makes of it with its --visibility step after the others.

Standard library only. Exit 0 when every check passes.
"""
import ast
import filecmp
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
EXAMPLE = os.path.join(ROOT, "examples", "okayscript_old_project")
SCRIPT = os.path.join(ROOT, "scripts", "okayscript_migrate_types.py")

spec = importlib.util.spec_from_file_location("okayscript_migrate_types", SCRIPT)
mig = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mig)

failures = []
passes = [0]


def check(ok, what):
    if ok:
        passes[0] += 1
    else:
        failures.append(what)
        print("FAIL " + what)


def reference(text, kind, native=False):
    """What the script makes of one file with the steps `okayscript migrate` runs (its upgrade())."""
    return mig.upgrade(text, kind, native)


def run(exe, *args):
    p = subprocess.run([exe, "migrate", *args], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def self_test_inputs():
    """The code inputs of the script's self-test, read from its source (lists of tuples whose first item is a string)."""
    tree = ast.parse(open(SCRIPT, encoding="utf-8").read())
    out = []
    for node in ast.walk(tree):
        if isinstance(node, ast.FunctionDef) and node.name == "self_test":
            for st in ast.walk(node):
                if isinstance(st, ast.Assign) and isinstance(st.value, ast.List):
                    name = st.targets[0].id if isinstance(st.targets[0], ast.Name) else ""
                    try:
                        cases = ast.literal_eval(st.value)
                    except ValueError:
                        continue
                    for c in cases:
                        if isinstance(c, tuple) and c and isinstance(c[0], str):
                            kind = c[2] if len(c) > 2 and isinstance(c[2], str) else "code"
                            if kind in ("code",):
                                out.append((name, c[0]))
    return out


def same_rules(exe, files, label):
    """files: (name, text, kind, native). Converts each with both tools."""
    work = tempfile.mkdtemp(prefix="okmig-same-")
    try:
        for k, (name, text, kind, native) in enumerate(files):
            ext = ".okayscene" if kind == "scene" else ".okay"
            path = os.path.join(work, f"case{k}{ext}")
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(text)
            want = reference(text, kind, native)
            code, got, err = run(exe, "--convert", path, *(["--native"] if native else []))
            check(code == 0 and got == want,
                  f"{label}: {name}: the command and the script differ\n  input  {text!r}\n  script {want!r}\n  cmd    {got!r} {err}")
    finally:
        shutil.rmtree(work)


def project_files(root):
    out = []
    for d, dirs, names in os.walk(root):
        dirs[:] = sorted(x for x in dirs if not x.startswith("."))
        for n in sorted(names):
            if n.endswith((".okay", ".okayscene", ".okayprefab")):
                p = os.path.join(d, n)
                out.append((os.path.relpath(p, root), open(p, encoding="utf-8", newline="").read(),
                            "code" if n.endswith(".okay") else "scene", False))
    return out


def command_checks(exe):
    work = tempfile.mkdtemp(prefix="okmig-cmd-")
    try:
        proj = os.path.join(work, "proj")
        shutil.copytree(EXAMPLE, proj)
        before = {n: t for n, t, _, _ in project_files(proj)}
        code, out, err = run(exe, proj)
        check(code == 0 and "to upgrade" in out and "a dry run" in out, f"dry run: exit {code}\n{out}{err}")
        native = "no native compiler" not in out  # step 9 (visibility) runs only in the okayscript with the compiler
        after_dry = {n: t for n, t, _, _ in project_files(proj)}
        check(after_dry == before, "the dry run changed a file")
        check(not os.path.exists(os.path.join(proj, ".okayscript-backup")), "the dry run made a backup folder")
        code, _, _ = run(exe, proj, "--check")
        check(code == 1, f"--check before the upgrade: exit {code}, want 1")
        listed = [l.split()[1] for l in out.splitlines() if l.strip().startswith("upgrade ")]
        check(len(listed) >= 3, f"the dry run lists {len(listed)} files to upgrade, want 3 or more:\n{out}")

        code, out, err = run(exe, proj, "--apply")
        check(code == 0 and "Upgraded" in out, f"--apply: exit {code}\n{out}{err}")
        backups = os.path.join(proj, ".okayscript-backup")
        stamps = os.listdir(backups) if os.path.isdir(backups) else []
        check(len(stamps) == 1, f"one backup folder, found {stamps}")
        if stamps:
            b = os.path.join(backups, stamps[0])
            check(os.path.isfile(os.path.join(b, "MIGRATE.txt")), "the backup has no MIGRATE.txt")
            for rel in listed:
                bp = os.path.join(b, rel)
                check(os.path.isfile(bp) and open(bp, encoding="utf-8", newline="").read() == before[rel],
                      f"the backup of {rel} is not the old file")
        now = {n: t for n, t, _, _ in project_files(proj)}
        # the script's result: steps 1 to 8 on each file, then (with the compiler) its step 9 on the whole copy
        ref = os.path.join(work, "ref")
        for rel in before:
            fp = os.path.join(ref, rel)
            os.makedirs(os.path.dirname(fp), exist_ok=True)
            with open(fp, "w", encoding="utf-8", newline="") as f:
                f.write(reference(before[rel], "scene" if not rel.endswith(".okay") else "code"))
        if native:
            import contextlib
            import io
            with contextlib.redirect_stdout(io.StringIO()):
                mig.visibility([os.path.join(ref, rel) for rel in before if rel.endswith(".okay")], "code", exe)
        wanted = {n: t for n, t, _, _ in project_files(ref)}
        for rel in before:
            want = wanted[rel]
            if rel in listed:
                check(now[rel] == want, f"{rel} after --apply is not what the script makes of it")
            else:
                check(now[rel] == before[rel], f"{rel} was not listed but changed")
        # idempotent: nothing more to do, and --apply again writes nothing and makes no second backup
        code, out, err = run(exe, proj)
        check(code == 0 and "Nothing to upgrade" in out and "0 to upgrade" in out, f"second dry run: exit {code}\n{out}{err}")
        code, _, _ = run(exe, proj, "--check")
        check(code == 0, f"--check after the upgrade: exit {code}, want 0")
        code, out, _ = run(exe, proj, "--apply")
        check(code == 0 and len(os.listdir(backups)) == 1, f"a second --apply wrote something: {out}")
        check({n: t for n, t, _, _ in project_files(proj)} == now, "a second --apply changed a file")

        # refusals: nothing is written while one file is refused
        for name, data, why in (("bad_utf8.okay", b"i32 x = 1\n\xff\xfe\n", "not UTF-8"),
                                ("open_string.okay", b'i32 x = 1\nstr s = "never closed\n', "an unclosed string"),
                                ("mixed.okay", b"i32 a = 1\r\ni32 b = 2\n", "mixed line ends")):
            p2 = os.path.join(work, "refuse-" + name)
            os.makedirs(p2)
            with open(os.path.join(p2, "good.okay"), "wb") as f:
                f.write(b"i32 y = 2\n")
            with open(os.path.join(p2, name), "wb") as f:
                f.write(data)
            code, out, err = run(exe, p2, "--apply")
            check(code == 3 and "REFUSED" in out, f"{why}: exit {code}, want 3\n{out}{err}")
            check(open(os.path.join(p2, "good.okay"), "rb").read() == b"i32 y = 2\n", f"{why}: the good file was written")
            check(open(os.path.join(p2, name), "rb").read() == data, f"{why}: the refused file was written")
            check(not os.path.exists(os.path.join(p2, ".okayscript-backup")), f"{why}: a backup was made")
            code, out, err = run(exe, p2, "--apply", "--skip-refused")
            check(code == 3 and open(os.path.join(p2, "good.okay"), "rb").read() == b"int y = 2\n",
                  f"{why}: --skip-refused did not upgrade the good file (exit {code})\n{out}{err}")
        # "\r\n" stays "\r\n"
        p3 = os.path.join(work, "crlf")
        os.makedirs(p3)
        with open(os.path.join(p3, "w.okay"), "wb") as f:
            f.write(b"i32 a = 1\r\nvoid on_start() {\r\n    print(a)\r\n}\r\n")
        code, out, err = run(exe, p3, "--apply")
        got = open(os.path.join(p3, "w.okay"), "rb").read()
        check(code == 0 and got == b"int a = 1\r\nfunction on_start() {\r\n    print(a)\r\n}\r\n",
              f"\\r\\n file: exit {code}, got {got!r}\n{out}{err}")
        # usage
        code, _, _ = run(exe)
        check(code == 64, f"no folder: exit {code}, want 64")
        code, _, _ = run(exe, os.path.join(work, "no-such-folder"))
        check(code == 66, f"a missing folder: exit {code}, want 66")
    finally:
        shutil.rmtree(work)


def history(exe, rev):
    names = subprocess.run(["git", "-C", ROOT, "ls-tree", "-r", "--name-only", rev], stdout=subprocess.PIPE,
                           check=True).stdout.decode().split("\n")
    files = []
    for n in names:
        if n.endswith((".okay", ".okayscene", ".okayprefab")) and not n.startswith("third_party/"):
            data = subprocess.run(["git", "-C", ROOT, "show", f"{rev}:{n}"], stdout=subprocess.PIPE).stdout
            try:
                text = data.decode("utf-8")
            except UnicodeDecodeError:
                continue
            if "\r" in text:
                continue
            files.append((n, text, "code" if n.endswith(".okay") else "scene", False))
    print(f"history {rev}: {len(files)} files")
    same_rules(exe, files, "history")


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    exe = os.path.abspath(argv[0])
    cases = self_test_inputs()
    same_rules(exe, [(n, t, "code", False) for n, t in cases], "self-test inputs")
    same_rules(exe, [(n, t, "code", True) for n, t in cases if "module" not in t], "self-test inputs, --native")
    same_rules(exe, project_files(EXAMPLE), "examples/okayscript_old_project")
    command_checks(exe)
    if "--history" in argv:
        i = argv.index("--history")
        history(exe, argv[i + 1] if i + 1 < len(argv) else "HEAD")
    print(f"test_okayscript_migrate_cmd: {passes[0]} passed, {len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
