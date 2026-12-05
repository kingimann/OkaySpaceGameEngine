#!/usr/bin/env python3
"""Does a change touch what ships in the engine? Decides whether a test build (dev channel) is worth starting.

Owner, 2026-12-05: "It shows me a new update everytime you put in a new pr which has nothing to do with the engine."
.github/workflows/test-build-on-push.yml used to start a test build for every push to main and every green pull
request, so a docs-only or test-only change still made the launcher offer a new build. This script is the filter:
a test build starts only when at least one changed file can change the programs or the files the installer ships.

  git diff --name-only A B | python3 scripts/engine_changed.py      prints "yes: <file>" or "no: <why>", exit 0 / 1
  python3 scripts/engine_changed.py --self-test

Rule (deny list, so a new folder counts as engine until it is listed here): a file does NOT change the engine when it
is documentation, a test, CI configuration or a changelog note. Everything else does, build scripts included, because
scripts/build-windows-dist.sh and CMake decide what ships. Standard library only.
"""
import re
import sys

# Paths that never reach a shipped program or the install folder.
NOT_ENGINE = [
    r"^docs/",                       # documentation and the wiki source
    r"\.md$",                        # any Markdown file (README, STATUS, ROADMAP, CLAUDE.md, ...)
    r"^tests/",                      # the engine's tests
    r"(^|/)tests?/",                 # tests inside a tool or library folder (tools/okayms/tests, okayscript/native/tests, ...)
    r"^scripts/tests/",              # tests of the scripts
    r"^\.github/",                   # CI configuration
    r"^\.claude/",                   # agent settings
    r"^dist/changelog\.d/",          # release-note drafts (they reach the notes only at a release)
    r"^LICENSE$",
    r"\.gitignore$|\.gitattributes$",
]
# Scripts that only check or report (lint, collision checks, generators of docs). Build and packaging scripts are
# deliberately NOT here: they change what ships.
NOT_ENGINE_SCRIPTS = re.compile(
    r"^scripts/(branch_lint|bug_patterns|collision_check|collab_lib|dup_lint|check_[a-z0-9_]+|gen_feature_map"
    r"|precheck|work_board|wiki_examples|integration_merge|main_position|engine_changed)\.(py|sh)$|^scripts/dup_baseline\.json$")
_NOT = [re.compile(p) for p in NOT_ENGINE]


def changes_engine(path):
    path = path.strip()
    if path.startswith("./"):
        path = path[2:]
    if not path:
        return False
    if NOT_ENGINE_SCRIPTS.match(path):
        return False
    return not any(p.search(path) for p in _NOT)


def decide(paths):
    """("yes", first engine file) or ("no", reason)."""
    paths = [p.strip() for p in paths if p.strip()]
    if not paths:
        return "no", "no changed files"
    for p in paths:
        if changes_engine(p):
            return "yes", p
    return "no", f"{len(paths)} changed file(s), none of them shipped (docs, tests, CI or checks only)"


def self_test():
    cases = [
        (["docs/rendering/okay_renderer.md"], "no"),
        (["STATUS.md", "CLAUDE.md", "docs/lanes.json"], "no"),
        (["tests/test_collab.cpp", "scripts/tests/test_collab.py"], "no"),
        (["tools/okayms/tests/plain_run.hpp", "okayscript/native/tests/bench/baseline.txt"], "no"),
        ([".github/workflows/ci.yml", "dist/changelog.d/x.txt"], "no"),
        (["scripts/dup_lint.py", "scripts/dup_baseline.json", "scripts/check_status_page.py"], "no"),
        (["docs/a.md", "engine/src/Render/OkayRenderer/OkayRenderer.cpp"], "yes"),
        (["launcher/main.cpp"], "yes"),
        (["scripts/build-windows-dist.sh"], "yes"),
        (["CMakeLists.txt"], "yes"),
        (["assets/shaders/okr/lit.okayshader"], "yes"),
        (["okayscript/native/src/Lower.cpp"], "yes"),
        (["examples/csharp/csharp_scripts.okayscene"], "yes"),
        (["brand_new_folder/thing.cpp"], "yes"),     # unknown counts as engine
        ([], "no"),
    ]
    bad = 0
    for paths, want in cases:
        got, why = decide(paths)
        if got != want:
            bad += 1
            print(f"FAIL {paths}: got {got} ({why}), want {want}")
    print(f"engine_changed self-test: {len(cases) - bad}/{len(cases)} pass")
    return 1 if bad else 0


def main():
    if "--self-test" in sys.argv:
        return self_test()
    answer, why = decide(sys.stdin.read().splitlines())
    print(f"{answer}: {why}")
    return 0 if answer == "yes" else 1


if __name__ == "__main__":
    sys.exit(main())
