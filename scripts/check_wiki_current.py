#!/usr/bin/env python3
"""Keeps the OkayScript wiki in step with the language (CLAUDE.md rule 5b; owner, 2026-12-04: "Whenever a language
feature, compiler command or standard library function is added, changed or removed, update the corresponding
documentation. Make documentation updates a permanent requirement of OkayScript development.").

A branch that changes the OkayScript compiler, its standard library or its command line must also change the wiki
source (docs/wiki/okayscript/), unless one of its commits says why the wiki needs no change, on a line of its own:

    Wiki-unchanged: <reason>     (for example "an internal refactor, no visible change", "a test only")

  check_wiki_current.py [--base origin/main] [--head HEAD]

Exit 0 when the wiki moved with the language (or a commit gave a reason), 1 when it did not, 2 on git problems.
"""
import argparse
import re
import subprocess
import sys

# What a user of the language can see: the compiler's front end and driver, the standard library, the language server.
LANGUAGE = re.compile(r"^(okayscript/native/src/|okayscript/okay/)")
WIKI = "docs/wiki/okayscript/"
REASON = re.compile(r"^Wiki-unchanged:\s*\S", re.M)


def git(*args):
    p = subprocess.run(["git", *args], capture_output=True, text=True)
    if p.returncode != 0:
        print(f"check_wiki_current: git {' '.join(args)} failed: {p.stderr.strip()}")
        sys.exit(2)
    return p.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", default="origin/main")
    ap.add_argument("--head", default="HEAD")
    a = ap.parse_args()
    changed = git("diff", "--name-only", f"{a.base}...{a.head}").split()
    language = [f for f in changed if LANGUAGE.match(f)]
    if not language:
        print("check_wiki_current: no change to the language, its library or its commands")
        return 0
    if any(f.startswith(WIKI) for f in changed):
        print(f"check_wiki_current: the wiki changed with the language ({len(language)} language file(s))")
        return 0
    log = git("log", "--format=%B", f"{a.base}..{a.head}")
    if REASON.search(log):
        print("check_wiki_current: a commit says why the wiki needs no change (Wiki-unchanged:)")
        return 0
    print("check_wiki_current: the OkayScript language, library or commands changed, but docs/wiki/okayscript/ did not:")
    for f in language[:10]:
        print(f"  {f}")
    print("Update the wiki page that describes it (scripts/wiki_examples.py must pass), or, if nothing a user can see")
    print("changed, add a line 'Wiki-unchanged: <reason>' to a commit message (CLAUDE.md rule 5b).")
    return 1


if __name__ == "__main__":
    sys.exit(main())
