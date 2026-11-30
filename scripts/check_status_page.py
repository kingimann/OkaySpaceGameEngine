#!/usr/bin/env python3
"""Check STATUS.md, the one short "what needs work" page at the repository root.

Fails (exit 1) when:
  - STATUS.md is missing;
  - it has no "Last updated: YYYY-MM-DD (after #N)" line near the top;
  - it is longer than MAX_LINES lines (the page must stay short; link to the long docs instead);
  - a relative link in it points at a file that does not exist.

Usage: python3 scripts/check_status_page.py [path/to/STATUS.md]
Run by scripts/precheck.sh and the Branch lint workflow. Standard library only.
"""
import os
import re
import sys

MAX_LINES = 200
LAST_UPDATED = re.compile(r"^Last updated: \d{4}-\d{2}-\d{2} \(after #\d+\)")


def main() -> int:
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "STATUS.md")
    if not os.path.isfile(path):
        print(f"check_status_page: {path} is missing (the owner's one-page status, see CLAUDE.md rule 5)")
        return 1
    with open(path, encoding="utf-8") as f:
        lines = f.read().splitlines()
    problems = []
    if not any(LAST_UPDATED.match(line) for line in lines[:10]):
        problems.append('no "Last updated: YYYY-MM-DD (after #N)" line in the first 10 lines')
    if len(lines) > MAX_LINES:
        problems.append(f"{len(lines)} lines, more than {MAX_LINES}: shorten it and link to the long docs instead")
    base = os.path.dirname(os.path.abspath(path))
    for n, line in enumerate(lines, 1):
        for target in re.findall(r"\]\(([^)\s]+)\)", line):
            if re.match(r"^[a-z]+:", target) or target.startswith("#"):
                continue
            file_part = target.split("#", 1)[0]
            if file_part and not os.path.exists(os.path.join(base, file_part)):
                problems.append(f"line {n}: link to a missing file: {file_part}")
    if problems:
        for p in problems:
            print(f"check_status_page: {p}")
        return 1
    print(f"check_status_page: ok ({len(lines)} lines)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
