#!/usr/bin/env python3
"""The C++ to OkayScript migration tracker's counter and checker (docs/status/okayscript_migration.md).

  python3 scripts/okayscript_migration.py count      the baseline: C/C++ lines of every tracked file by group
  python3 scripts/okayscript_migration.py update     rewrite the Lines column of the tracker's table from the code
  python3 scripts/okayscript_migration.py check      the tracker is valid: known statuses, every blocked row has a
                                                     plan, every row's paths exist, every engine folder is in some
                                                     row (nothing disappears); in the precheck
  python3 scripts/okayscript_migration.py check --lines   also: Lines matches the code (after `update`)

What is counted: files tracked by git with a C or C++ extension, every line (`wc -l`), so comments and blank lines are
in. Standard library and git only.
"""
import fnmatch
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TRACKER = ROOT / "docs" / "status" / "okayscript_migration.md"
EXTS = (".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hh", ".inl", ".ipp", ".mm", ".m")

STATUSES = [
    "Not started",
    "Blocked by missing language capability",
    "Missing capability under development",
    "Implementation in progress",
    "Integrated into the engine",
    "Under testing",
    "Verified replacement",
    "Original C++ implementation retired",
]

# The baseline's groups, first match wins. Tests are counted apart: they move with the code they test.
GROUPS = [
    ("Tests", ["tests/**", "okayscript/tests/**", "okayscript/native/tests/**", "okayui/tests/**", "**/tests/**",
               "tools/*/tests/**", "tools/*/test/**"]),
    ("Our compilers and build tools (self-hosting)", ["tools/okaycc/**", "tools/okayms/**", "tools/okaycodegen/**",
                                                      "tools/okaybuild/**", "tools/okaywinrun/**",
                                                      "okayscript/**"]),
    ("Platform ports (Android, iOS, Xbox, web)", ["platform/**"]),
    ("Engine (engine/)", ["engine/**"]),
    ("Editor (editor/)", ["editor/**"]),
    ("Launcher (launcher/)", ["launcher/**"]),
    ("OkayUI, OkayInput and shared editor/launcher code", ["okayui/**", "okayinput/**", "shared/**"]),
    ("Player, console, installer and other programs", ["**"]),
]


def tracked_files():
    out = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True, check=True).stdout
    return [f for f in out.splitlines() if f.endswith(EXTS)]


def line_count(path):
    try:
        with open(ROOT / path, "rb") as f:
            return sum(1 for _ in f)
    except OSError:
        return 0


def matches(path, pattern):
    if pattern.endswith("/**"):
        return path.startswith(pattern[:-3] + "/")
    return fnmatch.fnmatchcase(path, pattern)


def group_of(path):
    for name, patterns in GROUPS:
        if any(matches(path, p) for p in patterns):
            return name
    return GROUPS[-1][0]


def read_rows():
    """The tracker's table rows: dicts with the cells and the line number."""
    rows = []
    header = None
    for no, line in enumerate(TRACKER.read_text(encoding="utf-8").splitlines(), 1):
        if not line.startswith("|"):
            header = None if not line.strip() else header
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if cells and cells[0] == "System":
            header = cells
            continue
        if header is None or set(line.replace("|", "").strip()) <= set("-: "):
            continue
        row = dict(zip(header, cells))
        row["_line"] = no
        rows.append(row)
    return rows


def row_paths(row):
    return [p.strip(" `") for p in row.get("C++ code", "").split(",") if p.strip(" `") and p.strip() != "-"]


def row_lines(row, files):
    pats = row_paths(row)
    return sum(line_count(f) for f in files if any(matches(f, p) for p in pats))


def cmd_count():
    files = tracked_files()
    totals = {}
    for f in files:
        g = group_of(f)
        totals[g] = totals.get(g, 0) + line_count(f)
    commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, capture_output=True,
                            text=True).stdout.strip()
    print(f"C/C++ lines at {commit} ({len(files)} files)")
    for name, _ in GROUPS:
        print(f"  {totals.get(name, 0):>9,}  {name}")
    print(f"  {sum(totals.values()):>9,}  total")
    return 0


def cmd_update():
    files = tracked_files()
    text = TRACKER.read_text(encoding="utf-8").splitlines()
    for row in read_rows():
        if not row_paths(row):
            continue
        n = row_lines(row, files)
        line = text[row["_line"] - 1]
        cells = line.split("|")
        header = None
        for l in text[:row["_line"]][::-1]:
            if l.startswith("| System"):
                header = [c.strip() for c in l.strip().strip("|").split("|")]
                break
        if header and "Lines" in header:
            i = header.index("Lines") + 1
            cells[i] = f" {n:,} "
            text[row["_line"] - 1] = "|".join(cells)
    TRACKER.write_text("\n".join(text) + "\n", encoding="utf-8")
    return 0


def cmd_check(lines=False):
    files = tracked_files()
    errors = []
    rows = read_rows()
    covered = set()
    for row in rows:
        where = f"{TRACKER.relative_to(ROOT)}:{row['_line']}"
        status = row.get("Status", "")
        if status not in STATUSES:
            errors.append(f"{where}: status {status!r} is not one of: " + "; ".join(STATUSES))
        if status in STATUSES[1:3] and len(row.get("Blocker and plan", "").strip(" -")) < 20:
            errors.append(f"{where}: a blocked row needs its blocker and the plan that resolves it")
        pats = row_paths(row)
        for p in pats:
            hit = [f for f in files if matches(f, p)]
            if not hit:
                errors.append(f"{where}: `{p}` matches no tracked C/C++ file")
            covered.update(hit)
        if lines and pats and "Lines" in row:
            want = row_lines(row, files)
            have = int(re.sub(r"[^0-9]", "", row["Lines"]) or -1)
            if want != have:
                errors.append(f"{where}: Lines says {have:,}, the code has {want:,} (run `update`)")
    # Nothing disappears: every engine folder is in some row.
    folders = set()
    for f in files:
        m = re.match(r"(engine/(?:src|include/okay)/[^/]+)/", f)
        if m:
            folders.add(m.group(1))
    for folder in sorted(folders):
        if not any(c.startswith(folder + "/") for c in covered):
            errors.append(f"{folder}: no row of the tracker covers it")
    for e in errors:
        print("okayscript_migration:", e)
    print(f"okayscript_migration: {'ok' if not errors else 'FAILED'} ({len(rows)} rows, {len(errors)} errors)")
    return 1 if errors else 0


def main(argv):
    cmd = argv[1] if len(argv) > 1 else "check"
    if cmd == "count":
        return cmd_count()
    if cmd == "update":
        return cmd_update()
    if cmd == "check":
        return cmd_check("--lines" in argv)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
