#!/usr/bin/env python3
"""scripts/check_no_github_runtime.py: passes on the repository, and catches each kind of GitHub use in a planted tree."""
import os, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOL = os.path.join(ROOT, "scripts", "check_no_github_runtime.py")
fails = 0


def run(root, *extra):
    p = subprocess.run([sys.executable, "-I", TOOL, "--root", root] + list(extra), capture_output=True, text=True)
    return p.returncode, p.stdout


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    fails += 0 if cond else 1


code, out = run(ROOT)
check(code == 0, "the repository itself is clean:\n" + out)

with tempfile.TemporaryDirectory() as t:
    def put(rel, text):
        os.makedirs(os.path.dirname(os.path.join(t, rel)), exist_ok=True)
        open(os.path.join(t, rel), "w").write(text)
    put("launcher/a.cpp", '// https://github.com/in/a/comment is fine\n/* api.github.com too */\nint x;\n')
    check(run(t, "--code-only")[0] == 0, "comments are not code")
    for rel, text, what in [
        ("launcher/b.cpp", 'const char* u = "https://github.com/o/r/releases/latest/download/";\n', "a launcher URL"),
        ("editor/c.cpp", 'Open("https://api.github.com/repos/o/r/releases/latest");\n', "an editor API call"),
        ("player/d.hpp", 'auto s = "https://raw.githubusercontent.com/o/r/main/x";\n', "a player raw URL"),
        ("shared/e.hpp", 'auto s = "Report it on GitHub";\n', "the word GitHub in a shown string"),
        ("dist/README.txt", "see https://github.com/o/r\n", "a shipped file"),
        ("scripts/okayspace-installer.nsi", 'WriteRegStr HKLM "x" "URLInfoAbout" "https://github.com/o/r"\n', "the installer"),
        # Every shipped program, and every GitHub host (rule 19b, owner 2026-12-06: "make it sure by default").
        ("installer/sdk/src/p.cpp", 'return {"https://learn.example/x", "https://o.github.io/LICENSE"};\n', "a github.io page in the installer"),
        ("tools/okay-cli/e.cpp", 'const char* k = "get it from codeload.github.com/o/r/zip/main";\n', "codeload in the okay command line"),
        ("engine/src/n.cpp", 'Fetch("https://objects.githubusercontent.com/x");\n', "a download host in the engine"),
        ("browser/b.cpp", 'Open("https://github.githubassets.com/x.css");\n', "GitHub's assets in the browser"),
        ("platform/android/a.cpp", 'Pull("ghcr.io/o/image:1");\n', "the container registry in platform code"),
        ("launcher/g.cpp", 'auto u = "https://cdn.jsdelivr.net/gh/o/r@1/x.png";\n', "jsDelivr's GitHub route"),
        ("editor/h.cpp", 'Run({"remote", "add", "origin", "git@github.com:o/r.git"});\n', "a GitHub git remote"),
        ("rust/src/app/x.rs", 'let u = "https://github.com/o/r/issues/new";\n', "the app's Rust code"),
        ("editor/i.cpp", 'Say("Report it on GitHub");\n', "the word GitHub in the editor"),
        ("installer/app/j.cpp", 'Say("Download it from GitHub");\n', "the word GitHub in the installer"),
        ("tools/okay-cli/k.cpp", 'io.Say("see GitHub");\n', "the word GitHub in the command line"),
    ]:
        put(rel, text)
        code, out = run(t, "--code-only")
        check(code == 1 and rel in out, "catches " + what)
        os.remove(os.path.join(t, rel))
    put("launcher/f.cpp", 'auto s = "https://github.com/";   // github-ok: a reason\n')
    check(run(t, "--code-only")[0] == 0, "the marker allows a line")
    for rel, text, what in [
        ("installer/tests/t.cpp", 'auto u = "https://github.com/o/r";\n', "a test folder"),
        ("engine/src/CMakeLists.txt", 'FetchContent_Declare(x GIT_REPOSITORY https://github.com/o/r)\n', "a build-time CMake fetch"),
        ("platform/ios/tools/b.sh", '# runs on a GitHub macOS runner: https://github.com/o/r\n', "a build script"),
        ("launcher/n.cpp", 'auto u = "https://cdn.jsdelivr.net/npm/emoji-datasource@15.1.2/emoji.json";   // jsdelivr\'s npm route is not GitHub\n', "jsDelivr's npm route"),
        ("dist/THIRD_PARTY_NOTICES.txt", "Upstream-Name: x\nSource: https://x-fonts.github.io/\n", "a quoted licence notice's Source field"),
    ]:
        put(rel, text)
        code, out = run(t, "--code-only")
        check(code == 0, "skips " + what + ":\n" + out)
        os.remove(os.path.join(t, rel))
    put("dist/THIRD_PARTY_NOTICES.txt", "Homepage: https://x.github.io/\n")
    check(run(t, "--code-only")[0] == 1, "only the Source field of the notices may name GitHub")
    os.remove(os.path.join(t, "dist/THIRD_PARTY_NOTICES.txt"))
    code, out = run(t)
    check(code == 1 and "CMakeLists.txt" in out and "release.yml" in out and "public-account.json" in out, "the build checks fail on an empty tree")

print("%d failure(s)" % fails)
sys.exit(1 if fails else 0)
