#!/usr/bin/env python3
"""Write install-manifest.json: every file of a Windows release with its size and SHA-256.

The launcher's "Verify files" (launcher/InstallVerify.cpp) checks an install against it and repairs only the files that are
missing or changed. release.yml runs this after the programs are signed and before the zip is made (so the list holds the
exact bytes the zip and the installer carry); publish-supabase.sh uploads it as v<version>/install-manifest.json and puts its
size and SHA-256 in versions.json, so the signed index covers it.

  install_manifest.py make --dist build-win-dist --version 2.905.0 \
      --package OkaySpace-windows-v2.905.0.zip --package-root OkaySpace-windows-v2.905.0/ --out install-manifest.json
  install_manifest.py --self-test

Schema 1:
  { "schema": 1, "kind": "okayspace-install", "version": "2.905.0",
    "package": "OkaySpace-windows-v2.905.0.zip",          the release zip in the same version folder (repairs take other files from it)
    "packageRoot": "OkaySpace-windows-v2.905.0/",          the folder inside the zip that holds the install
    "files": [ { "path": "Tools/OkayEngine.exe", "size": 123, "sha256": "<64 hex>",
                 "part": "editor",                          "editor" for Tools/, else "launcher"
                 "source": "OkayEngine.exe" } ] }           only for the programs published on their own in v<version>/

Files that are user data on an install (settings, logs, the Versions/ Games/ Projects/ folders, dot-files) are left out, as the
launcher would ignore them anyway. Written for this repository.
"""
import argparse
import hashlib
import json
import os
import re
import sys
import tempfile

SCHEMA = 1
# The programs published on their own in v<version>/ (publish-supabase.sh NAMES), by their place in the install.
SOURCES = {
    "OkaySpace.exe": "OkaySpace.exe",
    "Tools/OkayEngine.exe": "OkayEngine.exe",
    "Tools/OkaySpacePlayer.exe": "OkaySpacePlayer.exe",
    "Tools/OkaySpaceBrowser.exe": "OkaySpaceBrowser.exe",
    "Tools/OkaySpaceScriptEditor.exe": "OkaySpaceScriptEditor.exe",
    "Tools/OkaySpaceVisualScript.exe": "OkaySpaceVisualScript.exe",
    "Tools/OkayConsole.exe": "OkayConsole.exe",
    "Tools/okay.exe": "okay.exe",
}
_VERSION_RE = re.compile(r"^\d+(\.\d+){1,3}$")
_NAME_RE = re.compile(r"^[A-Za-z0-9._-]{1,64}$")
_BAD_CHARS = set('\\:<>"|?*')
_DEVICES = {"con", "prn", "aux", "nul", "conin$", "conout$"} | {"com%d" % i for i in range(1, 10)} | {"lpt%d" % i for i in range(1, 10)}
# The same rule as okayverify::IsUserData (launcher/InstallVerify.cpp).
_USER_FOLDERS = {"versions", "games", "projects", "saves", "savegames", "logs", "crashes", "crashdumps", "screenshots", "cache",
                 "downloads", "backups", "mods"}
_USER_EXTS = (".cfg", ".ini", ".log", ".db", ".sqlite", ".sav")


def safe_rel_path(p):
    """The same rule as okayofficial::SafeRelPath: relative, forward slashes, nothing Windows treats specially."""
    if not p or len(p) > 400 or p.startswith("/"):
        return False
    if any(ord(c) < 0x20 or ord(c) == 0x7F or c in _BAD_CHARS for c in p):
        return False
    for part in p.split("/"):
        if part in ("", ".", "..") or part.endswith(".") or part.endswith(" "):
            return False
        if part.split(".")[0].lower() in _DEVICES:
            return False
    return True


def is_user_data(rel):
    low = rel.lower()
    parts = low.split("/")
    if len(parts) > 1 and parts[0] in _USER_FOLDERS:
        return True
    if any(p.startswith(".") for p in parts):
        return True
    return low.endswith(_USER_EXTS)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def build(dist, version, package="", package_root=""):
    if not _VERSION_RE.match(version or ""):
        raise ValueError("bad version %r" % version)
    if package and not _NAME_RE.match(package):
        raise ValueError("bad package name %r" % package)
    if package_root:
        package_root = package_root.rstrip("/")
        if not safe_rel_path(package_root):
            raise ValueError("bad package root %r" % package_root)
        package_root += "/"
    files, skipped, seen = [], [], set()
    for top, dirs, names in os.walk(dist):
        dirs.sort()
        for n in sorted(names):
            full = os.path.join(top, n)
            if os.path.islink(full) or not os.path.isfile(full):
                continue
            rel = os.path.relpath(full, dist).replace(os.sep, "/")
            if not safe_rel_path(rel):
                raise ValueError("unsafe file name in the release: %r" % rel)
            if is_user_data(rel):
                skipped.append(rel)
                continue
            if rel.lower() in seen:
                raise ValueError("two files differ only in case: %r" % rel)
            seen.add(rel.lower())
            e = {"path": rel, "size": os.path.getsize(full), "sha256": sha256_file(full),
                 "part": "editor" if rel.lower().startswith("tools/") else "launcher"}
            if rel in SOURCES:
                e["source"] = SOURCES[rel]
            files.append(e)
    if not files:
        raise ValueError("no files under %s" % dist)
    files.sort(key=lambda e: e["path"])
    m = {"schema": SCHEMA, "kind": "okayspace-install", "version": version, "files": files}
    if package:
        m["package"] = package
        m["packageRoot"] = package_root
    return m, skipped


def _cmd_make(a):
    try:
        m, skipped = build(a.dist, a.version, a.package or "", a.package_root or "")
    except (ValueError, OSError) as e:
        sys.stderr.write("install_manifest: %s\n" % e)
        return 1
    for s in skipped:
        sys.stderr.write("install_manifest: left out %s (user data on an install)\n" % s)
    missing = [p for p in ("OkaySpace.exe", "Tools/OkayEngine.exe") if p not in {f["path"] for f in m["files"]}]
    if missing and not a.allow_partial:
        sys.stderr.write("install_manifest: the release has no %s\n" % ", ".join(missing))
        return 1
    with open(a.out, "w", encoding="utf-8") as f:
        json.dump(m, f, indent=1, sort_keys=False)
        f.write("\n")
    total = sum(e["size"] for e in m["files"])
    print("install_manifest: %d files, %d bytes -> %s" % (len(m["files"]), total, a.out))
    return 0


def _self_test():
    fails = []

    def check(cond, what):
        if not cond:
            fails.append(what)

    with tempfile.TemporaryDirectory() as d:
        def put(rel, data):
            p = os.path.join(d, *rel.split("/"))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(data)
        put("OkaySpace.exe", b"MZlauncher")
        put("Tools/OkayEngine.exe", b"MZeditor")
        put("Tools/VERSION.txt", b"2.905.0\n")
        put("examples/boat/boat_lake.okayscene", b"{}")
        put("launcher.cfg", b"user")          # never in a release, but left out if it were
        put("Tools/.hidden", b"x")
        m, skipped = build(d, "2.905.0", "OkaySpace-windows-v2.905.0.zip", "OkaySpace-windows-v2.905.0")
        paths = [e["path"] for e in m["files"]]
        check(paths == sorted(paths), "sorted")
        check(paths == ["OkaySpace.exe", "Tools/OkayEngine.exe", "Tools/VERSION.txt", "examples/boat/boat_lake.okayscene"], "paths %r" % paths)
        check(sorted(skipped) == ["Tools/.hidden", "launcher.cfg"], "skipped %r" % skipped)
        byp = {e["path"]: e for e in m["files"]}
        check(byp["Tools/OkayEngine.exe"]["sha256"] == hashlib.sha256(b"MZeditor").hexdigest(), "sha")
        check(byp["Tools/OkayEngine.exe"]["size"] == 8, "size")
        check(byp["Tools/OkayEngine.exe"]["source"] == "OkayEngine.exe" and "source" not in byp["Tools/VERSION.txt"], "source")
        check(byp["Tools/VERSION.txt"]["part"] == "editor" and byp["OkaySpace.exe"]["part"] == "launcher", "part")
        check(m["packageRoot"] == "OkaySpace-windows-v2.905.0/" and m["schema"] == 1, "header")
        for bad in ("x", "2.905.0; rm", ""):
            try:
                build(d, bad)
                check(False, "accepted version %r" % bad)
            except ValueError:
                pass
        try:
            build(d, "2.905.0", "../evil.zip")
            check(False, "accepted a bad package")
        except ValueError:
            pass
    for p in ("a/../b", "C:/x", "con.txt", "a\\b", "x.", "/abs", ""):
        check(not safe_rel_path(p), "safe %r" % p)
    for p in ("Tools/OkayEngine.exe", "xbox-src/engine/src/Core/Image.cpp"):
        check(safe_rel_path(p) and not is_user_data(p), "fine %r" % p)
    for p in ("Versions/2.9/Tools/a.exe", "news.cfg", "Tools/imgui.ini", ".okayofficial/x"):
        check(is_user_data(p), "user %r" % p)
    if fails:
        for f in fails:
            print("FAIL: " + f)
        return 1
    print("install_manifest self-test: ok")
    return 0


def main(argv):
    if argv[1:] == ["--self-test"]:
        return _self_test()
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd")
    m = sub.add_parser("make")
    m.add_argument("--dist", required=True)
    m.add_argument("--version", required=True)
    m.add_argument("--package")
    m.add_argument("--package-root")
    m.add_argument("--out", required=True)
    m.add_argument("--allow-partial", action="store_true", help="tests only: a dist without the launcher or the editor")
    a = ap.parse_args(argv[1:])
    if a.cmd == "make":
        return _cmd_make(a)
    ap.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
