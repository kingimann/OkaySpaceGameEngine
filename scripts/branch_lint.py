#!/usr/bin/env python3
"""Cheap checks on what a branch adds (the diff against origin/main). Used by .github/workflows/branch-lint.yml.

  python3 scripts/branch_lint.py includes [--base origin/main] [--head HEAD | --rev <commit>]
  python3 scripts/branch_lint.py secrets  ...
  python3 scripts/branch_lint.py docs     ...
  python3 scripts/branch_lint.py binaries ...      (no built programs or big binary files in git)
  python3 scripts/branch_lint.py dups     ...      (scripts/dup_lint.py check: pasted code and new copies of shared helpers)
  python3 scripts/branch_lint.py okayinput ...     (the input core includes no engine header but its short allowed list)
  python3 scripts/branch_lint.py bgfx     ...      (bgfx / bx / bimg headers only inside OkayRenderer's backend folder)
  python3 scripts/branch_lint.py all      ...      (includes + secrets + binaries + docs + dups + okayinput + bgfx)
  python3 scripts/branch_lint.py mingw    ...      -fsyntax-only with the MinGW win32 compiler on the changed engine/ files

includes: CLAUDE.md rule 21a. The Windows programs are cross-compiled with MinGW's "win32" thread model, which has no
          <mutex>, <thread>, <condition_variable> or std::call_once. Added lines that use them under engine/ shared/
          okayui/ launcher/ editor/ player/ fail the check (a line inside an `#if` that mentions _WIN32 or a Linux/web
          macro is only a warning). Use debugutil::SpinLock (engine/include/okay/Debug/DebugUtil.hpp), atomics, or the
          existing wrappers. Tests/ may use <thread>. Add `lint-allow: win32-thread` on the line to silence it.
secrets:  private keys, sk-/ghp_/github_pat_/AKIA tokens, and long hex/base64 strings next to key/token/secret/password.
binaries: fails when a branch ADDS or CHANGES a built program or library (.exe .dll .so .dylib .a .lib .pdb .o .msi .dmg .appimage)
          or an archive (.zip .7z .rar .tar .gz .tgz .xz .bz2), or any other binary file over 200 KB, unless its extension
          is an asset type that is legitimately binary (fonts, png/jpg/gif/webp, audio, video, ico, .okaymesh/.okayscene
          examples, wycheproof/test fixtures under tests/). Programs are built by CI and the release workflow, never
          committed (the owner's rule, 2026-11-16). `lint-allow` cannot silence it: add an extension to ASSET_EXT in this file
          (and say why in the PR) if a new asset type is really needed. Screenshots/pictures under docs/ or at the repo root are refused
          (owner rule, 2026-11-17: no screenshots in the repo); test fixtures under tests/, okayui/tests/, assets/, examples/ are fine.
okayinput: the input core library (okayinput/, docs/engine/input_plan.md section 7) has no engine link. Every file under
          okayinput/ may include its own headers (okayinput/include/okay/Input/...) and, from engine/include, only the
          header-only files in OKAYINPUT_ALLOWED (math, string and number-text helpers, the controller interface
          okay/Platform/Gamepad.hpp).
          Any other "okay/..." or engine include (okay/Core/Prefs.hpp, okay/Scene/..., okay/Render/..., okay/Components/...)
          is an error. The whole folder is checked, not only the branch's lines. The ctest okay_input_no_engine runs it too.
bgfx:     OkayRenderer keeps bgfx behind its own API (docs/rendering/okay_renderer.md, "Isolation"). Only files under
          engine/src/Render/OkayRenderer/bgfx/ (the backend) and third_party/bgfx/ (the fork itself) may include a bgfx, bx or
          bimg header (<bgfx/...>, <bx/...>, <bimg/...>, quoted too). Any other file in the repository that does is an error.
          The whole tree is checked, not only the branch's lines. The ctest okay_renderer_isolation runs it too.
docs:     warns when engine/ editor/ launcher/ code changed and no docs/**/*.md changed (CLAUDE.md rule 5).
dups:     runs scripts/dup_lint.py check (every language): a block pasted from elsewhere, or a new copy of a helper listed in
          docs/engine/shared_code.md (FNV, CRC-32, Base64, Trim/Split, JSON escape ...), is an error; a near copy with renamed
          names is a warning. `dup-allow: <reason>` on the line silences it. Plain rules: docs/process/no_duplicates.md.
mingw:    compiles each changed header and source under engine/ with the MinGW cross compiler (MINGW_CXX, default
          x86_64-w64-mingw32-g++-win32, else x86_64-w64-mingw32-g++). Files that include SDL, imgui, GL, X11, sodium, curl
          or openssl headers are skipped (the SDK is not installed here) and listed. Errors are warnings, never fatal.
Exit code 1 only for includes, secrets, binaries, dups, okayinput and bgfx findings that are errors. Prints GitHub annotations (::error / ::warning).
Standard library and git only.
"""
import argparse, os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import collab_lib as L

THREAD_RE = re.compile(r"#\s*include\s*<(mutex|thread|condition_variable|shared_mutex|future)>|\bstd::(call_once|once_flag|mutex|recursive_mutex|timed_mutex|shared_mutex|thread|jthread|condition_variable(?:_any)?|lock_guard|unique_lock|scoped_lock|async|future|promise)\b")
SCOPE_DIRS = ("engine/", "okayinput/", "shared/", "okayui/", "launcher/", "editor/", "player/")
SRC_EXT = (".hpp", ".h", ".inc", ".cpp", ".cc", ".c")
PLATFORM_GUARD_RE = re.compile(r"#\s*(?:if|ifdef|ifndef|elif)\b.*(_WIN32|__linux__|__unix__|__APPLE__|__EMSCRIPTEN__|OKAY_PLATFORM|OKAY_NO_WIN)")
SECRET_PATTERNS = [
    ("private key", re.compile(r"-----BEGIN (?:RSA |EC |DSA |OPENSSH |PGP |ENCRYPTED )?PRIVATE KEY")),
    ("OpenAI-style key", re.compile(r"\bsk-[A-Za-z0-9_-]{20,}")),
    ("GitHub token", re.compile(r"\b(?:ghp|gho|ghs|ghu|ghr)_[A-Za-z0-9]{30,}|\bgithub_pat_[A-Za-z0-9_]{30,}")),
    ("AWS access key id", re.compile(r"\bAKIA[0-9A-Z]{16}\b")),
    ("Slack token", re.compile(r"\bxox[abprs]-[A-Za-z0-9-]{20,}")),
]
ENTROPY_RE = re.compile(r"(?i)(key|token|secret|passw(?:or)?d)[^\n]{0,40}?[\"'=:\s]([A-Fa-f0-9]{40,}|[A-Za-z0-9+/_-]{40,}={0,2})[\"'\s;,)]*$")
ENTROPY_SKIP_DIRS = ("config/", "tests/", "docs/", "engine/src/Crypto/", "engine/include/okay/Crypto/", "supabase/", "examples/", "assets/",
                     "third_party/bgfx/")   # the bgfx fork as upstream wrote it (API GUIDs and tables); the key patterns still apply


def added_lines(root, base, head, rev=None):
    """Yield (path, line number in the new file, text) for every added line."""
    args = ["diff", "-U0", "-M", "--diff-filter=AMR"]   # -M: a moved file (git mv) adds only the lines it changed
    args += [f"{rev}^", rev] if rev else [f"{base}...{head}"]
    cur, ln = None, 0
    for line in L.git(root, *args).splitlines():
        if line.startswith("+++ "):
            cur = line[6:] if line.startswith("+++ b/") else None
        elif line.startswith("@@"):
            m = re.match(r"@@ -\d+(?:,\d+)? \+(\d+)", line)
            ln = int(m.group(1)) if m else 0
        elif line.startswith("+") and cur:
            yield cur, ln, line[1:]
            ln += 1


def changed_files(root, base, head, rev=None):
    args = ["diff", "--name-only", "--no-renames"] + ([f"{rev}^", rev] if rev else [f"{base}...{head}"])
    return [x for x in L.git(root, *args).splitlines() if x]


def guard_nearby(root, ref, path, line_no):
    """True when one of the 25 lines before line_no, in the file at ref, is an #if naming a platform macro."""
    txt = L.git(root, "show", f"{ref}:{path}").splitlines()
    lo = max(0, line_no - 26)
    return any(PLATFORM_GUARD_RE.search(t) for t in txt[lo:line_no - 1])


def check_includes(root, base, head, rev=None):
    findings = []
    ref = rev or head
    for path, ln, text in added_lines(root, base, head, rev):
        if not path.startswith(SCOPE_DIRS) or not path.endswith(SRC_EXT):
            continue
        if "lint-allow: win32-thread" in text:
            continue
        code = text.split("//", 1)[0]  # a mention inside a // comment is not a use
        if code.lstrip().startswith(("*", "/*")):
            continue  # inside a block comment: a mention is not a use
        m = THREAD_RE.search(code)
        if not m:
            continue
        is_header = path.endswith((".hpp", ".h", ".inc"))
        guarded = guard_nearby(root, ref, path, ln)
        sev = "warning" if guarded else "error"
        what = m.group(0).strip()
        findings.append({"sev": sev, "file": path, "line": ln, "text": text.strip()[:120],
                         "msg": f"{what} in {'a header' if is_header else 'a source file'} the Windows build compiles (MinGW 'win32' threads have no "
                                f"<mutex>/<thread>/<condition_variable>/std::call_once). Use debugutil::SpinLock (Debug/DebugUtil.hpp), "
                                f"atomics or an existing wrapper; CLAUDE.md rule 21a." + (" (inside a platform #if: check it really is not built for Windows)" if guarded else "")})
    return findings


def check_secrets(root, base, head, rev=None):
    findings = []
    for path, ln, text in added_lines(root, base, head, rev):
        if "lint-allow: secret" in text:
            continue
        for name, rx in SECRET_PATTERNS:
            if rx.search(text):
                findings.append({"sev": "error", "file": path, "line": ln, "text": "<hidden>", "msg": f"looks like a {name}. Secrets go in GitHub secrets, never in the repo (rule 15)."})
        if not path.startswith(ENTROPY_SKIP_DIRS) and ENTROPY_RE.search(text) and not re.search(r"(?i)public|sha-?256|hash|checksum|digest", text):
            findings.append({"sev": "error", "file": path, "line": ln, "text": "<hidden>", "msg": "a long hex/base64 string next to key/token/secret/password. If it is not a secret, add 'lint-allow: secret' on the line."})
    return findings


def check_docs(root, base, head, rev=None):
    files = changed_files(root, base, head, rev)
    code = [f for f in files if f.startswith(("engine/", "editor/", "launcher/")) and f.endswith(SRC_EXT)]
    docs = [f for f in files if f.startswith("docs/") and f.endswith(".md")]
    if code and not docs:
        return [{"sev": "warning", "file": code[0], "line": 1, "text": "",
                 "msg": f"{len(code)} code files changed under engine/ editor/ launcher/ but no docs/**/*.md changed (any folder under docs/). Add or update the matching guide, a docs/try_it/<id>-<slug>.md entry (not the generated docs/try_it.md) and the feature map (rule 5, rule 4a)."}]
    return []


# The input core's include rule (also run by the ctest okay_input_no_engine, okayinput/CMakeLists.txt).
OKAYINPUT_ALLOWED = ("okay/Math/Mathf.hpp", "okay/Math/Vec2.hpp", "okay/Core/StringUtil.hpp", "okay/Core/StringId.hpp",
                     "okay/Core/NumberParse.hpp",
                     "okay/Platform/Gamepad.hpp")
QUOTED_INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"')


def check_okayinput(root):
    findings = []
    base = os.path.join(root, "okayinput")
    own = os.path.join(base, "include")
    for dirpath, _dirs, names in os.walk(base):
        for name in sorted(names):
            if not name.endswith(SRC_EXT):
                continue
            path = os.path.join(dirpath, name)
            rel = os.path.relpath(path, root).replace(os.sep, "/")
            if rel.startswith("okayinput/tests/"):
                continue   # tests may include the test harness (tests/test_framework.hpp)
            try:
                lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
            except OSError:
                continue
            for ln, text in enumerate(lines, 1):
                m = QUOTED_INCLUDE_RE.match(text)
                if not m:
                    continue
                inc = m.group(1)
                if os.path.exists(os.path.join(own, inc)) or os.path.exists(os.path.join(dirpath, inc)) or inc in OKAYINPUT_ALLOWED:
                    continue
                findings.append({"sev": "error", "file": rel, "line": ln, "text": text.strip()[:120],
                                 "msg": f'the input core (okayinput/) must not include engine headers: "{inc}" is not one of its own '
                                        f"headers nor in its allowed header-only list ({', '.join(OKAYINPUT_ALLOWED)}). Add a seam in "
                                        f"okay/Input/InputHost.hpp that the engine fills in (docs/engine/input_plan.md section 7)."})
    return findings


# OkayRenderer's isolation rule (also run by the ctest okay_renderer_isolation, tests/CMakeLists.txt).
BGFX_ALLOWED_DIRS = ("engine/src/Render/OkayRenderer/bgfx/", "third_party/bgfx/")
BGFX_INCLUDE_RE = re.compile(r'^\s*#\s*(?:include|import)\s*[<"]\s*(bgfx|bx|bimg)/')
BGFX_SCAN_EXT = SRC_EXT + (".mm", ".m", ".hh", ".hxx", ".cxx", ".ipp", ".inl")
BGFX_SKIP_DIRS = {".git", "node_modules", "build", "out", ".cache", ".claude"}   # .claude: agents' local worktrees (git-ignored, not the branch)


def check_bgfx(root):
    findings = []
    for dirpath, dirs, names in os.walk(root):
        dirs[:] = [d for d in dirs if d not in BGFX_SKIP_DIRS and not d.startswith(("build-", "cmake-build"))]
        rel_dir = os.path.relpath(dirpath, root).replace(os.sep, "/")
        rel_dir = "" if rel_dir == "." else rel_dir + "/"
        if rel_dir.startswith(BGFX_ALLOWED_DIRS):
            dirs[:] = []
            continue
        for name in sorted(names):
            if not name.endswith(BGFX_SCAN_EXT):
                continue
            path = os.path.join(dirpath, name)
            try:
                lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
            except OSError:
                continue
            for ln, text in enumerate(lines, 1):
                m = BGFX_INCLUDE_RE.match(text)
                if m:
                    findings.append({"sev": "error", "file": rel_dir + name, "line": ln, "text": text.strip()[:120],
                                     "msg": f"only OkayRenderer's backend (engine/src/Render/OkayRenderer/bgfx/) may include {m.group(1)} "
                                            "headers. Use okay/Render/OkayRenderer/Device.hpp (or OkayRendererC.h) instead, and add what "
                                            "is missing there (docs/rendering/okay_renderer.md, Isolation)."})
    return findings


SKIP_INCLUDE_RE = re.compile(r'#\s*include\s*[<"](SDL|imgui|GL/|GLES|X11/|sodium|curl/|openssl/|libsodium|vulkan|emscripten|stb_)')


def check_mingw(root, base, head, rev=None, workers=4):
    import shutil, subprocess, tempfile
    from concurrent.futures import ThreadPoolExecutor
    cxx = os.environ.get("MINGW_CXX") or next((c for c in ("x86_64-w64-mingw32-g++-win32", "x86_64-w64-mingw32-g++") if shutil.which(c)), None)
    files = [f for f in changed_files(root, base, head, rev) if f.startswith(("engine/", "okayinput/")) and f.endswith((".hpp", ".h", ".cpp"))
             and os.path.exists(os.path.join(root, f))]
    if not files:
        print("mingw: no changed engine/ headers or sources, nothing to check", file=sys.stderr); return []
    if not cxx:
        print("mingw: no MinGW compiler installed here; skipped", file=sys.stderr); return []
    todo, skipped = [], []
    for f in files:
        try: body = open(os.path.join(root, f), encoding="utf-8", errors="replace").read()
        except OSError: continue
        (skipped if SKIP_INCLUDE_RE.search(body) else todo).append(f)
    inc = ["-Iokayinput/include", "-Iengine/include", "-Iengine/src", "-Ishared", "-Iokayui/include", "-Itests"]
    tmp = tempfile.mkdtemp(prefix="mingwlint")
    def one(f):
        src = os.path.join(root, f)
        if f.endswith((".hpp", ".h")):
            rel = (f[len("engine/include/"):] if f.startswith("engine/include/") else
                   f[len("okayinput/include/"):] if f.startswith("okayinput/include/") else os.path.abspath(src))
            src = os.path.join(tmp, re.sub(r"\W", "_", f) + ".cpp")
            open(src, "w").write(f'#include "{rel}"\n')
        # windows.h defines near and far as empty macros; a variable or member named so compiles here but not in the
        # Windows build (PR #1671: Water.hpp's `float far`). Define them the same way so the check fails here too.
        p = subprocess.run([cxx, "-std=c++17", "-fsyntax-only", "-w", "-DNOMINMAX", "-Dnear=", "-Dfar=", *inc, src], cwd=root, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace", timeout=120)
        return f, p.returncode, p.stderr
    findings = []
    with ThreadPoolExecutor(workers) as ex:
        for f, rc, err in ex.map(one, todo):
            if rc == 0: continue
            first = next((l for l in err.splitlines() if "error" in l), err.strip()[:200])
            if "No such file or directory" in first:
                skipped.append(f + " (a header is not installed here)"); continue
            findings.append({"sev": "warning", "file": f, "line": 1, "text": first[:160], "msg": "does not compile with the MinGW cross compiler: " + first[:200]})
    shutil.rmtree(tmp, ignore_errors=True)
    print(f"mingw: compiler {cxx}; checked {len(todo)} files, skipped {len(skipped)}" + (": " + ", ".join(skipped[:8]) if skipped else ""), file=sys.stderr)
    return findings


PROGRAM_EXT = (".exe", ".dll", ".so", ".dylib", ".a", ".lib", ".pdb", ".o", ".msi", ".dmg", ".appimage", ".apk", ".ipa", ".wasm", ".zip", ".7z", ".rar",
               ".tar", ".gz", ".tgz", ".xz", ".bz2", ".jar")
ASSET_EXT = (".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".ico", ".tga", ".ttf", ".otf", ".woff", ".woff2", ".wav", ".ogg", ".mp3", ".flac", ".mp4", ".webm",
             ".okaymesh", ".okayscene", ".okaypack", ".okayanim", ".pdf",
             # .fbx: a model file is an asset, not a build output. The importer's tests need real ones, e.g. the copies of the
             # owner's OpenWar models in tests/assets/fbx/openwar (2026-12-15), because CI does not pull Git LFS files.
             ".fbx")
BIG_BINARY_BYTES = 200 * 1024
ALLOW_PATH_PREFIXES = ()
IMAGE_EXT = (".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp")
# Owner rule (2026-11-17): no screenshots in the repository. Pictures a test compares against live under tests/, okayui/tests/, assets/ or examples/.
NO_PICTURE_PREFIXES = ("docs/",)


def check_binaries(root, base, head, rev=None):
    """Added or changed files that are programs/archives (any size) or binary files over 200 KB with a non-asset extension."""
    args = ["diff", "--numstat", "--no-renames", "--diff-filter=AM"] + ([f"{rev}^", rev] if rev else [f"{base}...{head}"])
    findings = []
    for line in L.git(root, *args).splitlines():
        parts = line.split("\t", 2)
        if len(parts) != 3:
            continue
        path, is_bin = parts[2], parts[0] == "-" and parts[1] == "-"
        if path.startswith(ALLOW_PATH_PREFIXES):
            continue
        ext = os.path.splitext(path)[1].lower()
        if ext in IMAGE_EXT and (path.startswith(NO_PICTURE_PREFIXES) or "/" not in path):
            findings.append({"sev": "error", "file": path, "line": 1, "text": "", "msg": "screenshots and pictures are not stored in the repository (owner rule, 2026-11-17). Keep pictures outside the repo (an OKAY_SHOT_DIR or temp folder) and describe them in words. Pictures that a test compares against belong under tests/, okayui/tests/, assets/ or examples/."})
            continue
        if ext in PROGRAM_EXT:
            findings.append({"sev": "error", "file": path, "line": 1, "text": "", "msg": f"a built program, library or archive ({ext}) must not be committed. CI and the release workflow build it; add the path to .gitignore."})
            continue
        if is_bin and ext not in ASSET_EXT:
            try:
                size = int(L.git(root, "cat-file", "-s", f"{rev or head}:{path}").strip())
            except (ValueError, OSError, RuntimeError):
                size = BIG_BINARY_BYTES + 1
            if size > BIG_BINARY_BYTES:
                findings.append({"sev": "error", "file": path, "line": 1, "text": "", "msg": f"a binary file of {size // 1024} KB with the extension '{ext or '(none)'}' is not an allowed asset type. Do not commit built files; if it is a real asset, add its extension to ASSET_EXT in scripts/branch_lint.py and say why."})
    return findings


def emit(findings, label):
    err = 0
    for f in findings:
        print(f"::{f['sev']} file={f['file']},line={f['line']},title={label}::{f['msg']}")
        print(f"  {f['sev'].upper()} {label} {f['file']}:{f['line']}: {f['msg']}" + (f"\n      {f['text']}" if f["text"] else ""), file=sys.stderr)
        err += f["sev"] == "error"
    return err


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("check", choices=["includes", "secrets", "docs", "binaries", "dups", "mingw", "okayinput", "bgfx", "all"])
    ap.add_argument("--root", default=".")
    ap.add_argument("--base", default="origin/main")
    ap.add_argument("--head", default="HEAD")
    ap.add_argument("--rev", help="check one commit (its changes against its parent) instead of base...head")
    a = ap.parse_args()
    root = L.repo_root(a.root)
    err = 0
    if a.check in ("includes", "all"):
        f = check_includes(root, a.base, a.head, a.rev); err += emit(f, "win32-threads")
        print(f"includes: {len(f)} finding(s)", file=sys.stderr)
    if a.check in ("secrets", "all"):
        f = check_secrets(root, a.base, a.head, a.rev); err += emit(f, "secret")
        print(f"secrets: {len(f)} finding(s)", file=sys.stderr)
    if a.check in ("binaries", "all"):
        f = check_binaries(root, a.base, a.head, a.rev); err += emit(f, "binary-file")
        print(f"binaries: {len(f)} finding(s)", file=sys.stderr)
    if a.check in ("okayinput", "all"):
        f = check_okayinput(root); err += emit(f, "okayinput-include")
        print(f"okayinput: {len(f)} finding(s)", file=sys.stderr)
    if a.check in ("bgfx", "all"):
        f = check_bgfx(root); err += emit(f, "bgfx-isolation")
        print(f"bgfx: {len(f)} finding(s)", file=sys.stderr)
    if a.check in ("docs", "all"):
        f = check_docs(root, a.base, a.head, a.rev); emit(f, "docs")
        print(f"docs: {len(f)} finding(s)", file=sys.stderr)
    if a.check in ("dups", "all"):
        import subprocess
        rng = ["--base", f"{a.rev}^", "--head", a.rev] if a.rev else ["--base", a.base, "--head", a.head]
        rc = subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "dup_lint.py"), "check", "--root", root, *rng]).returncode
        err += rc != 0
        print(f"dups: {'errors found' if rc else 'clean'}", file=sys.stderr)
    if a.check == "mingw":
        f = check_mingw(root, a.base, a.head, a.rev); emit(f, "mingw")
    return 1 if err else 0


if __name__ == "__main__":
    sys.exit(main())
