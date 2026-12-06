#!/usr/bin/env python3
"""OkayInstaller's --sdks on Linux (stage 5): the real program with its own HOME, a PATH it can see, and the mobile tools'
sdks.json in the places the Android tools would write it.

  installer_sdks_cli.py <okay-installer program>

Runs: the command-line errors (--json without --sdks, an unknown target, --sdks with another action); the text for the
saved choice (Windows when none was saved) and for --targets; --details; --json (parsed, every target and row checked); a
MinGW-w64 GCC on PATH found with its version (a fake folder with GCC's lib/gcc/<target>/<version> layout); the Android row
with no sdks.json, a good one, one of format version 2 and a damaged one; a saved dev_targets.json being used. Off Windows
the Windows SDK, Visual Studio and the GDK always say Missing (no registry, no vswhere). Written for this repository."""
import json
import os
import shutil
import subprocess
import sys
import tempfile

PROGRAM = os.path.abspath(sys.argv[1])
fails = []
checks = 0


def check(cond, what):
    global checks
    checks += 1
    if not cond:
        fails.append(what)
        print("FAIL: " + what, flush=True)


def put(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(data)


def main():
    work = tempfile.mkdtemp(prefix="okayinstaller-sdks-")
    env = {"HOME": os.path.join(work, "home"), "XDG_DATA_HOME": os.path.join(work, "home", ".local", "share"),
           "LANG": "C.UTF-8", "PATH": "/nonexistent"}
    os.makedirs(env["HOME"], exist_ok=True)
    sdks_json = os.path.join(env["XDG_DATA_HOME"], "OkaySpace", "sdks.json")

    def run(args, extra=None):
        e = dict(env)
        if extra:
            e.update(extra)
        p = subprocess.run([PROGRAM] + args, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        return p.returncode, p.stdout.decode("utf-8", "replace")

    try:
        rc, out = run(["--json"])
        check(rc == 2 and "only for --sdks" in out, "--json without --sdks is exit 2")
        rc, out = run(["--sdks", "--targets", "ios"])
        check(rc == 2 and "unknown target" in out, "an unknown target is exit 2")
        rc, out = run(["--sdks", "--list"])
        check(rc == 2, "--sdks with another action is exit 2")
        rc, out = run(["--help"])
        check(rc == 0 and "--sdks" in out and "never downloads" in out, "--help lists --sdks")

        # Nothing saved: Windows only, everything optional, so "Ready." with three Missing rows.
        rc, out = run(["--sdks"])
        check(rc == 0, "--sdks is exit 0")
        check(out.startswith("Development tools for: Windows\n"), "the default target is Windows")
        check("Windows: Ready." in out and out.count("optional   Missing") == 3, "Windows rows are optional and missing here")
        check("Get it: https://visualstudio.microsoft.com/visual-cpp-build-tools/" in out, "the Build Tools page is named")
        check("never downloads" in out and "Web:" not in out, "only the chosen target is shown")

        # A MinGW-w64 GCC on PATH, found with its version from lib/gcc.
        mingw = os.path.join(work, "mingw64")
        put(os.path.join(mingw, "bin", "x86_64-w64-mingw32-g++"), "")
        os.makedirs(os.path.join(mingw, "lib", "gcc", "x86_64-w64-mingw32", "14.2.0"))
        rc, out = run(["--sdks", "--details"], {"PATH": os.path.join(mingw, "bin")})
        check("MinGW-w64 GCC" in out and "Found 14.2.0" in out, "MinGW-w64 GCC on PATH is found with its version")
        check("Oldest version accepted: 13" in out and "Oldest version accepted: 10.0.17763.0" in out, "--details shows the minimums")
        os.makedirs(os.path.join(mingw, "lib", "gcc", "x86_64-w64-mingw32", "11.1.0"))
        shutil.rmtree(os.path.join(mingw, "lib", "gcc", "x86_64-w64-mingw32", "14.2.0"))
        rc, out = run(["--sdks"], {"PATH": os.path.join(mingw, "bin")})
        check("Too old 11.1.0" in out, "an old MinGW-w64 GCC is too old")

        # All targets: Web needs Emscripten (missing: 1 thing to do), Xbox needs MSVC and the Windows SDK (2 things), the GDK is
        # only detected / not detected, Android is managed by the Android tools (no sdks.json).
        rc, out = run(["--sdks", "--targets", "all"])
        check("Web: 1 thing to do." in out and "Xbox (Developer Mode): 2 things to do." in out, "web and xbox summaries")
        check("Microsoft GDK" in out and "Not detected" in out and "Official page: https://learn.microsoft.com/gaming/gdk/" in out, "the GDK row")
        check("Android: Managed by the Android tools." in out and "not written sdks.json" in out, "no sdks.json: managed")

        rc, out = run(["--sdks", "--targets", "all", "--json"])
        doc = json.loads(out)
        check(doc["format"] == "okayinstaller-sdks-report" and doc["version"] == 1, "the JSON report's format")
        check([t["target"] for t in doc["targets"]] == ["windows", "web", "xbox", "android"], "the JSON report's targets")
        rows = {(t["target"], r["id"]): r for t in doc["targets"] for r in t["rows"]}
        check(rows[("xbox", "windows-sdk")]["required"] and rows[("xbox", "windows-sdk")]["state"] == "missing", "xbox needs the Windows SDK")
        check(rows[("xbox", "gdk")]["required"] is False and rows[("xbox", "gdk")]["state"] == "missing", "the GDK is optional")
        check(rows[("android", "android")]["managedBy"] == "android-tools", "android is managed")
        check(rows[("windows", "msvc")]["minimum"] == "14.30", "the JSON carries the minimum")

        # A good sdks.json (format version 1).
        put(sdks_json, json.dumps({"format": "okayspace-sdks", "version": 1, "sdks": [
            {"id": "android-sdk", "name": "Android SDK", "version": "34.0.0", "path": "/opt/android-sdk", "state": "found"},
            {"id": "android-ndk", "name": "Android NDK", "version": "21.4", "state": "too-old", "note": "Update the NDK with the Android tools.",
             "getUrl": "https://developer.android.com/ndk/downloads"}]}))
        rc, out = run(["--sdks", "--targets", "android"])
        check("Android: 1 thing to do." in out, "android summary from a good sdks.json")
        check("Android SDK" in out and "Found 34.0.0" in out and "Too old 21.4" in out, "android rows from sdks.json")
        check("Update the NDK with the Android tools." in out and "https://developer.android.com/ndk/downloads" in out, "the note and page from sdks.json")
        # Another format version: managed by the Android tools, never guessed at.
        put(sdks_json, json.dumps({"format": "okayspace-sdks", "version": 2, "toolchains": {}}))
        rc, out = run(["--sdks", "--targets", "android"])
        check(rc == 0 and "Managed by the Android tools." in out and "format version 2" in out, "an unknown version is managed")
        # Damaged.
        put(sdks_json, '{"format": "okayspace-sdks", "version": 1, "sdks": [')
        rc, out = run(["--sdks", "--targets", "android"])
        check(rc == 0 and "could not be read" in out, "a damaged sdks.json is managed and says why")

        # The page's saved choice is what --sdks uses without --targets.
        put(os.path.join(env["XDG_DATA_HOME"], "OkayInstaller", "dev_targets.json"),
            json.dumps({"format": "okayinstaller-dev-targets", "version": 1, "targets": ["web", "xbox"]}))
        rc, out = run(["--sdks"])
        check(out.startswith("Development tools for: Web, Xbox (Developer Mode)\n"), "the saved targets are used")
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("installer_sdks_cli: %d checks, %d failed" % (checks, len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
