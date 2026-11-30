#!/usr/bin/env python3
"""OkayInstaller, the program, end to end on Linux: a fake release folder, its own HOME, and the unattended command line.

  installer_program_e2e.py <okay-installer program> <scripts/okayinstaller_pack.py> [--wine <wine wrapper>]

Runs: the command-line errors and exit codes; an install from a payload folder; --list; verify (right, then a damaged file:
exit 12); repair; modify (components off and on); update to the next version; an offline installer (the program with a
deflated payload appended by okayinstaller_pack.py) installing with no option but the folder, then its maintenance copy
uninstalling it while the person's file stays; a crash in the middle of an install (OKAY_INSTALLER_FAULT, a test build only)
then --recover undo and --recover finish; and an online install from installer/windows/probe/range_server.py on 127.0.0.1
(no outside host), with a pinned manifest, a wrong pin, and a damaged file on the server.

With --wine the program is a Windows build run through Wine (only the parts that need no crash hook and no Linux paths).
Written for this repository."""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile

PROGRAM = os.path.abspath(sys.argv[1])
PACK = os.path.abspath(sys.argv[2])
WINE = sys.argv[sys.argv.index("--wine") + 1] if "--wine" in sys.argv else None
HERE = os.path.dirname(os.path.abspath(__file__))
RANGE_SERVER = os.path.join(HERE, "..", "..", "windows", "probe", "range_server.py")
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
    with open(path, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode())


def get(path):
    with open(path, "rb") as f:
        return f.read()


def make_dist(d, version):
    put(os.path.join(d, "OkaySpace.exe"), b"MZlauncher " + version.encode() + b" " + b"L" * 20000)
    put(os.path.join(d, "Tools", "OkayEngine.exe"), b"MZeditor " + version.encode() + bytes(range(256)) * 200)
    put(os.path.join(d, "Tools", "VERSION.txt"), version + "\n")
    put(os.path.join(d, "README.txt"), "Double-click OkaySpace.exe\n")
    put(os.path.join(d, "examples", "boat", "boat_lake.okayscene"), '{"scene": "boat"}')
    put(os.path.join(d, "examples", "water", "lake.okayscene"), '{"scene": "lake"}' * 50)
    put(os.path.join(d, "Assets", "Textures", "grass.png"), b"\x89PNG" + b"\x00" * 3000)
    put(os.path.join(d, "xbox-src", "README.txt"), "xbox sources")
    subprocess.check_call([sys.executable, PACK, "manifest", "--dist", d, "--version", version,
                           "--out", os.path.join(d, "install-manifest.json")], stdout=subprocess.DEVNULL)
    put(os.path.join(d, "LICENCE.txt"), "Test licence.\n")
    return d


def main():
    work = tempfile.mkdtemp(prefix="okayinstaller-e2e-")
    env = dict(os.environ)
    env["HOME"] = os.path.join(work, "home")
    env["XDG_DATA_HOME"] = os.path.join(work, "home", ".local", "share")
    env["LANG"] = "C.UTF-8"
    env.pop("OKAY_INSTALLER_FAULT", None)
    os.makedirs(env["HOME"], exist_ok=True)
    server = None

    def run(args, extra_env=None, program=PROGRAM):
        e = dict(env)
        if extra_env:
            e.update(extra_env)
        cmd = ([WINE] if WINE else []) + [program] + args
        p = subprocess.run(cmd, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
        out = p.stdout.decode("utf-8", "replace")
        print("$ %s -> %d\n%s" % (" ".join(args), p.returncode, "".join("    " + l + "\n" for l in out.splitlines()[:12])), flush=True)
        return p.returncode, out

    try:
        rel1 = make_dist(os.path.join(work, "rel", "2.905.0"), "2.905.0")
        rel2 = make_dist(os.path.join(work, "rel", "2.906.0"), "2.906.0")
        root = os.path.join(work, "Apps", "Okay Space")   # a space in the name
        q = ["--quiet", "--accept-licence"]

        # ---- the command line itself
        rc, out = run(["--help"])
        check(rc == 0 and "--accept-licence" in out and "Exit codes" in out, "--help")
        rc, out = run(["--version"])
        check(rc == 0 and "OkayInstaller" in out, "--version")
        check(run(["--bogus"])[0] == 2, "unknown option is exit 2")
        check(run(["--quiet"])[0] == 2, "--quiet without an action is exit 2")
        check(run(["--install", "--quiet", "--payload", rel1, "--dir", root])[0] == 3, "no --accept-licence is exit 3")
        check(run(["--install"] + q + ["--dir", root])[0] == 4, "no payload is exit 4")
        check(run(["--install"] + q + ["--payload", os.path.join(work, "nothing"), "--dir", root])[0] == 4, "missing payload is exit 4")
        check(not os.path.exists(root), "nothing made by the refused runs")

        # ---- install from a payload folder (the release folder as it is), log where asked
        log = os.path.join(work, "logs", "install.log")
        rc, out = run(["--install"] + q + ["--payload", rel1, "--dir", root, "--components", "examples", "--log", log])
        check(rc == 0, "install from a folder")
        check(get(os.path.join(root, "Tools", "OkayEngine.exe")) == get(os.path.join(rel1, "Tools", "OkayEngine.exe")), "editor installed")
        check(os.path.exists(os.path.join(root, "examples", "boat", "boat_lake.okayscene")), "examples installed")
        check(not os.path.exists(os.path.join(root, "Assets")) and not os.path.exists(os.path.join(root, "xbox-src")), "unchosen components not installed")
        check(os.path.exists(log) and "install okayspace 2.905.0" in get(log).decode(), "the log is where --log said")
        rc, out = run(["--list"])
        check(rc == 0 and "okayspace 2.905.0 user installed" in out and root in out, "--list shows the install")
        check(run(["--install"] + q + ["--payload", rel1, "--dir", root])[0] == 5, "a second install into the same folder is exit 5")

        # ---- verify, damage, repair; the person's own file is never touched
        put(os.path.join(root, "examples", "boat", "my_notes.txt"), "mine")
        check(run(["--verify", "--quiet", "--dir", root])[0] == 0, "verify: all right")
        put(os.path.join(root, "Tools", "OkayEngine.exe"), b"tampered")
        os.remove(os.path.join(root, "README.txt"))
        rc, out = run(["--verify", "--quiet", "--dir", root])
        check(rc == 12 and "Tools/OkayEngine.exe" in out and "README.txt" in out, "verify: 2 files missing or changed is exit 12")
        check(get(os.path.join(root, "Tools", "OkayEngine.exe")) == b"tampered", "verify changes nothing")
        check(run(["--repair", "--quiet", "--dir", root, "--payload", rel2])[0] == 4, "repair with another version's files is exit 4")
        rc, out = run(["--repair", "--quiet", "--dir", root, "--payload", rel1])
        check(rc == 0 and get(os.path.join(root, "Tools", "OkayEngine.exe")) == get(os.path.join(rel1, "Tools", "OkayEngine.exe")), "repair puts the file back")
        check(get(os.path.join(root, "examples", "boat", "my_notes.txt")) == b"mine", "repair leaves the person's file")

        # ---- modify: no optional components, then all of them
        rc, out = run(["--modify", "--quiet", "--dir", root, "--payload", rel1, "--components", "none"])
        check(rc == 0 and not os.path.exists(os.path.join(root, "examples", "water")), "modify removes a component's files")
        check(get(os.path.join(root, "examples", "boat", "my_notes.txt")) == b"mine", "modify leaves the person's file (and its folder)")
        rc, out = run(["--modify", "--quiet", "--dir", root, "--payload", rel1, "--components", "examples,assets,xbox"])
        check(rc == 0 and os.path.exists(os.path.join(root, "xbox-src", "README.txt")) and os.path.exists(os.path.join(root, "Assets", "Textures", "grass.png")), "modify adds components")
        check(run(["--modify", "--quiet", "--dir", root, "--payload", rel1, "--components", "nope"])[0] != 0, "an unknown component is refused")

        # ---- update to the next version (asked for; never forced)
        rc, out = run(["--update", "--quiet", "--dir", root, "--payload", rel2])
        check(rc == 0 and get(os.path.join(root, "Tools", "VERSION.txt")) == b"2.906.0\n", "update to 2.906.0")
        rc, out = run(["--list"])
        check("okayspace 2.906.0 user installed" in out, "--list shows 2.906.0")

        # ---- an offline installer: the program with a deflated payload appended
        offline = os.path.join(work, "dl", "OkaySpace-Offline-Installer")
        os.makedirs(os.path.dirname(offline), exist_ok=True)
        subprocess.check_call([sys.executable, PACK, "offline", "--dist", rel1, "--manifest", os.path.join(rel1, "install-manifest.json"),
                               "--installer", PROGRAM, "--out", offline, "--deflate", "--licence", os.path.join(rel1, "LICENCE.txt")],
                              stdout=subprocess.DEVNULL)
        os.chmod(offline, 0o755)
        root2 = os.path.join(work, "Apps", "Side")
        rc, out = run(["--install"] + q + ["--dir", root2], program=offline)
        check(rc == 0 and "built in" in out and os.path.exists(os.path.join(root2, "OkaySpace.exe")), "offline installer installs with its own payload")
        rc, out = run(["--list"])
        check("okayspace 2.905.0" in out and "okayspace 2.906.0" in out, "two versions side by side")
        progs = os.path.join(env["XDG_DATA_HOME"], "OkayInstaller", "programs")
        maint = [os.path.join(progs, d, "okay-installer") for d in sorted(os.listdir(progs))] if os.path.isdir(progs) else []
        check(len(maint) == 2, "a maintenance copy per install (%d)" % len(maint))
        sizes = sorted(os.path.getsize(m) for m in maint)
        check(sizes and all(s == os.path.getsize(PROGRAM) for s in sizes), "the maintenance copies are the program without its payload")
        put(os.path.join(root2, "Projects", "game", "main.okayscene"), "my game")
        m2 = [m for m in maint if get(m) == get(PROGRAM)]
        # the copy of the offline install: run it to uninstall (Apps & features' QuietUninstallString does the same on Windows)
        rc, out = run(["--uninstall", "--quiet", "--root", root2], program=maint[0])
        if rc != 0:   # it was the other install's copy: both copies are the same program, either one uninstalls either install
            pass
        check(rc == 0 and not os.path.exists(os.path.join(root2, "OkaySpace.exe")), "the maintenance copy uninstalls")
        check(get(os.path.join(root2, "Projects", "game", "main.okayscene")) == b"my game", "uninstall keeps the person's project")
        check("kept" in out, "uninstall lists what it kept")
        check(len(m2) == 2, "both maintenance copies are this program")

        # ---- a crash (a power cut) in the middle of an install, then recovery: undo, and finish
        root3 = os.path.join(work, "Apps", "Crash")
        for choice in ("undo", "finish"):
            rc, out = run(["--install"] + q + ["--payload", rel1, "--dir", root3], {"OKAY_INSTALLER_FAULT": "crash:op6:after"})
            check(rc == 99, "the crash hook stops the program (%d)" % rc)
            check(os.path.exists(os.path.join(root3, ".okayinstall", "txn", "plan.json")), "the journal is on the disk after the crash")
            rc, out = run(["--list"])
            check("Pending" in out or "pending" in out.lower(), "--list shows the interrupted install")
            rc, out = run(["--recover", choice, "--quiet", "--payload", rel1])
            check(rc == 0, "--recover " + choice)
            if choice == "undo":
                check(not os.path.exists(root3), "undo leaves nothing")
            else:
                check(run(["--verify", "--quiet", "--dir", root3])[0] == 0, "finish leaves a complete install")
                check(run(["--uninstall", "--quiet", "--dir", root3])[0] == 0 and not os.path.exists(root3), "and it uninstalls")
        # A crash in the middle of an uninstall, then an ordinary run of the same job: it is put back first, then done
        rc, out = run(["--install"] + q + ["--payload", rel1, "--dir", root3])
        check(rc == 0, "install for the uninstall crash")
        rc, out = run(["--uninstall", "--quiet", "--dir", root3], {"OKAY_INSTALLER_FAULT": "crash:op3:after"})
        check(rc == 99, "crash during uninstall")
        rc, out = run(["--uninstall", "--quiet", "--dir", root3])
        check(rc == 0 and not os.path.exists(os.path.join(root3, "OkaySpace.exe")), "the next uninstall recovers and finishes")

        # ---- online: a local range server over a release tree (no outside host)
        site = os.path.join(work, "site")
        shutil.copytree(rel1, os.path.join(site, "latest"))
        server = subprocess.Popen([sys.executable, RANGE_SERVER, site], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        port = int(server.stdout.readline().decode().strip())
        url = "http://127.0.0.1:%d/{channel}" % port
        mtext = get(os.path.join(site, "latest", "install-manifest.json"))
        pin = hashlib.sha256(mtext).hexdigest()
        root4 = os.path.join(work, "Apps", "Online")
        rc, out = run(["--install"] + q + ["--source-url", url, "--manifest-sha256", "0" * 64, "--dir", root4])
        check(rc == 4 and not os.path.exists(root4), "a wrong manifest pin is exit 4, nothing made")
        rc, out = run(["--install"] + q + ["--source-url", "http://example.invalid/x", "--dir", root4])
        check(rc == 4, "plain http to another computer is refused (exit 4)")
        put(os.path.join(site, "latest", "Tools", "OkayEngine.exe"), b"not the right bytes")
        rc, out = run(["--install"] + q + ["--source-url", url, "--manifest-sha256", pin, "--dir", root4], {"OKAY_INSTALLER_RETRY_MS": "5"})
        check(rc == 7 and not os.path.exists(os.path.join(root4, "OkaySpace.exe")), "a file that does not match its SHA-256 is refused (exit 7)")
        shutil.copy(os.path.join(rel1, "Tools", "OkayEngine.exe"), os.path.join(site, "latest", "Tools", "OkayEngine.exe"))
        rc, out = run(["--install"] + q + ["--source-url", url, "--manifest-sha256", pin, "--dir", root4])
        check(rc == 0 and "online" in out and get(os.path.join(root4, "Tools", "OkayEngine.exe")) == get(os.path.join(rel1, "Tools", "OkayEngine.exe")), "online install")
        check(run(["--verify", "--quiet", "--dir", root4])[0] == 0, "the online install verifies")
        rc, out = run(["--install"] + q + ["--source-url", url.replace("{channel}", "nothing"), "--dir", os.path.join(work, "Apps", "None")])
        check(rc == 4, "a server folder with no manifest is exit 4")
    finally:
        if server:
            server.kill()
            server.wait()
        shutil.rmtree(work, ignore_errors=True)
    print("installer_program_e2e: %d checks, %d failed" % (checks, len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
