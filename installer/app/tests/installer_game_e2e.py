#!/usr/bin/env python3
"""OkayInstaller stage 4 end to end: a game's installer, built and run.

A fake exported game (a program, data, movies, a soundtrack) and installer settings as the editor saves them
(ProjectSettings/installer.json) go through okay-game-installer, the editor's builder on the command line (C++, no Python at
run time). The produced <Game>-Setup is the real OkayInstaller program with the game appended; this test then runs it with
stage 3's unchanged command line and its own HOME:

  --quiet --install with optional components chosen (and with none), the "Branding:" line, --list, --verify (0, then 12 after
  a file is damaged), --repair, the maintenance copy with the game's look next to it uninstalling while a save file stays;
  the online stub (only the program, the branding and the address) installing from range_server.py on 127.0.0.1, and the same
  stub refusing a hosted manifest that changed after it was built (the pin); a JPEG named .png refused as the logo.

  installer_game_e2e.py <okay-installer> <okay-game-installer> <range_server.py>

With WINE=<wine wrapper> in the environment the produced Setup is run under Wine instead (then <okay-installer> is the Windows
OkayInstaller.exe the Setup is built on, and the Linux-only checks of the maintenance folder are skipped).
Written for this repository (test only, never shipped)."""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

PROGRAM, TOOL, RANGE_SERVER = sys.argv[1], sys.argv[2], sys.argv[3]
WINE = os.environ.get("WINE", "")
checks = 0
fails = []


def check(ok, what):
    global checks
    checks += 1
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    if not ok:
        fails.append(what)


def put(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode("utf-8"))


def get(path):
    with open(path, "rb") as f:
        return f.read()


def wpath(p):
    """A folder as the program takes it: under Wine a full Windows path on the Z: drive (Wine maps it to /)."""
    return "Z:" + p.replace("/", "\\") if WINE else p


def png(w, h, rgb):
    """A plain RGB PNG (test data only)."""
    raw = b"".join(b"\x00" + bytes(rgb) * w for _ in range(h))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


def main():
    work = tempfile.mkdtemp(prefix="okayinstaller-game-e2e-")
    env = dict(os.environ)
    env["HOME"] = os.path.join(work, "home")
    env["XDG_DATA_HOME"] = os.path.join(work, "home", ".local", "share")
    env["LANG"] = "C.UTF-8"
    os.makedirs(env["HOME"], exist_ok=True)
    server = None

    def run(program, args):
        cmd = ([WINE] if WINE else []) + [program] + args
        p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
        out = p.stdout.decode("utf-8", "replace")
        print("$ %s %s -> %d\n%s" % (os.path.basename(program), " ".join(args), p.returncode,
                                     "".join("    " + l + "\n" for l in out.splitlines()[:14])), flush=True)
        return p.returncode, out

    def build(settings, project, export, out):
        put(os.path.join(project, "ProjectSettings", "installer.json"), json.dumps(settings, indent=1))
        p = subprocess.run([TOOL, "build", "--settings", os.path.join(project, "ProjectSettings", "installer.json"), "--export", export,
                            "--installer", PROGRAM, "--out", out, "--project", project], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
        text = p.stdout.decode("utf-8", "replace")
        print("$ okay-game-installer build -> %d\n%s" % (p.returncode, "".join("    " + l + "\n" for l in text.splitlines())), flush=True)
        return p.returncode, text

    try:
        project = os.path.join(work, "Star Miner Project")
        export = os.path.join(project, "Builds", "StarMiner")
        put(os.path.join(export, "StarMiner.exe"), b"P" * 20000)
        put(os.path.join(export, "StarMiner_Data", "level.okayscene"), b"level " * 900)
        put(os.path.join(export, "Movies", "intro.mp4"), os.urandom(30000))
        put(os.path.join(export, "Music", "theme.ogg"), os.urandom(12000))
        put(os.path.join(project, "Art", "logo.png"), png(48, 48, (224, 102, 42)))
        put(os.path.join(project, "Art", "back.png"), png(200, 120, (16, 24, 32)))
        settings = {"kind": "okay-game-installer", "formatVersion": 1, "productName": "Star Miner", "publisher": "Okay Games",
                    "version": "1.2.0", "description": "Dig, build and fly.", "logo": "Art/logo.png", "background": "Art/back.png",
                    "accent": "#e0662a", "header": "#101820", "licenceText": "Star Miner licence (test).",
                    "groups": [{"id": "movies", "name": "Movies", "patterns": ["Movies/"], "default": True},
                               {"id": "music", "name": "Soundtrack", "patterns": ["**/*.ogg"], "default": False}],
                    "online": True, "onlineUrl": "http://127.0.0.1:1/{channel}", "pinManifest": True}
        out = os.path.join(work, "out")

        # ---- refusals first: a JPEG as the logo
        put(os.path.join(project, "Art", "photo.png"), b"\xff\xd8\xff\xe0" + b"j" * 200)
        bad = dict(settings, logo="Art/photo.png")
        rc, text = build(bad, project, export, os.path.join(work, "out-bad"))
        check(rc == 3 and "The logo is a JPEG file" in text and not os.path.exists(os.path.join(work, "out-bad", "StarMiner-Setup.exe")),
              "a JPEG named .png is refused as the logo, nothing built")
        p = subprocess.run([TOOL, "check-image", os.path.join(project, "Art", "logo.png")], stdout=subprocess.PIPE)
        check(p.returncode == 0, "check-image accepts the PNG logo")

        # ---- the online address needs the server's port: start it first, over the folder the build will write
        site = os.path.join(work, "site")
        os.makedirs(site)
        server = subprocess.Popen([sys.executable, RANGE_SERVER, site], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        port = int(server.stdout.readline().decode().strip())
        settings["onlineUrl"] = "http://127.0.0.1:%d/starminer/{channel}" % port
        rc, text = build(settings, project, export, out)
        setup = os.path.join(out, "StarMiner-Setup.exe")
        stub = os.path.join(out, "StarMiner-Setup-Online.exe")
        check(rc == 0 and os.path.isfile(setup) and os.path.isfile(stub) and "Install with no window" in text, "the builder made the offline and online installers")
        check(get(setup)[:len(get(PROGRAM))] == get(PROGRAM), "the Setup is the OkayInstaller program with the game appended")
        os.chmod(setup, 0o755)
        os.chmod(stub, 0o755)
        q = ["--quiet", "--accept-licence"]

        # ---- the offline Setup, unattended, stage 3's command line unchanged
        rc, o = run(setup, ["--install", "--quiet"])
        check(rc == 3, "--quiet --install without --accept-licence is exit 3")
        root = os.path.join(work, "Games", "Star Miner")
        rc, o = run(setup, ["--install"] + q + ["--dir", wpath(root), "--components", "music"])
        check(rc == 0 and "Branding: Star Miner by Okay Games, logo, background" in o, "install with the soundtrack only; the branding is read")
        check(get(os.path.join(root, "StarMiner.exe")) == get(os.path.join(export, "StarMiner.exe")) and
              get(os.path.join(root, "Music", "theme.ogg")) == get(os.path.join(export, "Music", "theme.ogg")) and
              not os.path.exists(os.path.join(root, "Movies")), "the chosen components and only them")
        check(not os.path.exists(os.path.join(root, "installer-branding.json")) and not os.path.exists(os.path.join(root, "branding")),
              "the branding is not installed as a game file")
        if WINE:   # Windows only: the Apps & features entry carries the game's publisher, the Start menu its shortcut
            p = subprocess.run([WINE, "reg", "query", "HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", "/s"],
                               env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
            reg = p.stdout.decode("utf-8", "replace")
            check("Okay Games" in reg and "Star Miner" in reg and "OkayInstaller.star-miner." in reg, "the Apps & features entry has the game's name and publisher")
            prefix = env.get("WINEPREFIX", os.path.join(env["HOME"], ".wine"))
            links = []
            for dp, _, fs_ in os.walk(os.path.join(prefix, "drive_c", "users")):
                links += [os.path.join(dp, f) for f in fs_ if f == "Star Miner.lnk"]
            check(any("Start Menu" in l for l in links), "the game's Start menu shortcut (Star Miner.lnk)")
        rc, o = run(setup, ["--list"])
        check(rc == 0 and "star-miner 1.2.0 user installed" in o, "--list shows the game")
        rc, o = run(setup, ["--modify", "--quiet", "--dir", wpath(root), "--components", "movies,music"])
        check(rc == 0 and os.path.isfile(os.path.join(root, "Movies", "intro.mp4")), "--modify adds the movies")
        put(os.path.join(root, "StarMiner_Data", "level.okayscene"), b"damaged")
        rc, o = run(setup, ["--verify", "--quiet", "--dir", wpath(root)])
        check(rc == 12, "--verify finds the damaged file (exit 12)")
        rc, o = run(setup, ["--repair", "--quiet", "--dir", wpath(root)])
        check(rc == 0 and get(os.path.join(root, "StarMiner_Data", "level.okayscene")) == get(os.path.join(export, "StarMiner_Data", "level.okayscene")), "--repair")
        root2 = os.path.join(work, "Games", "Plain")
        rc, o = run(setup, ["--install"] + q + ["--dir", wpath(root2), "--components", "none"])
        check(rc == 0 and not os.path.exists(os.path.join(root2, "Movies")) and not os.path.exists(os.path.join(root2, "Music")),
              "--components none installs the game alone")
        check(run(setup, ["--uninstall", "--quiet", "--dir", wpath(root2)])[0] == 0 and not os.path.exists(os.path.join(root2, "StarMiner.exe")), "uninstall it")

        # ---- the maintenance copy: outside the install, plain program, the game's look next to it (Linux paths)
        if not WINE:
            progs = os.path.join(env["XDG_DATA_HOME"], "OkayInstaller", "programs")
            copies = [os.path.join(progs, d) for d in os.listdir(progs)] if os.path.isdir(progs) else []
            check(len(copies) == 1, "one maintenance copy")
            maint = os.path.join(copies[0], "okay-installer") if copies else ""
            check(bool(maint) and get(maint) == get(PROGRAM) and os.path.isfile(os.path.join(copies[0], "installer-branding.json")) and
                  os.path.isfile(os.path.join(copies[0], "branding", "logo.png")), "the maintenance copy is the plain program with the game's branding next to it")
            put(os.path.join(root, "saves", "slot1.sav"), b"my save")
            rc, o = run(maint, ["--uninstall", "--quiet", "--dir", wpath(root)])
            check(rc == 0 and not os.path.exists(os.path.join(root, "StarMiner.exe")) and get(os.path.join(root, "saves", "slot1.sav")) == b"my save",
                  "uninstall from the maintenance copy keeps the player's save")
        else:
            put(os.path.join(root, "saves", "slot1.sav"), b"my save")
            rc, o = run(setup, ["--uninstall", "--quiet", "--dir", wpath(root)])
            check(rc == 0 and not os.path.exists(os.path.join(root, "StarMiner.exe")) and get(os.path.join(root, "saves", "slot1.sav")) == b"my save",
                  "uninstall keeps the player's save")

        # ---- the online stub: upload online/ to the address, then install from it
        shutil.copytree(os.path.join(out, "online"), os.path.join(site, "starminer", "latest"))
        check(os.path.getsize(stub) - os.path.getsize(PROGRAM) < 20000 < os.path.getsize(setup) - os.path.getsize(PROGRAM),
              "the online stub carries no game files (only the branding and the licence)")
        root3 = os.path.join(work, "Games", "Online")
        rc, o = run(stub, ["--install"] + q + ["--dir", wpath(root3)])
        check(rc == 0 and "online" in o and "Branding: Star Miner" in o and get(os.path.join(root3, "StarMiner.exe")) == get(os.path.join(export, "StarMiner.exe")) and
              os.path.isfile(os.path.join(root3, "Movies", "intro.mp4")) and not os.path.exists(os.path.join(root3, "Music")), "online install with the default components")
        check(run(stub, ["--verify", "--quiet", "--dir", wpath(root3)])[0] == 0, "the online install verifies")
        mpath = os.path.join(site, "starminer", "latest", "install-manifest.json")
        m = json.loads(get(mpath))
        m["version"] = "1.2.1"
        put(mpath, json.dumps(m))
        rc, o = run(stub, ["--install"] + q + ["--dir", wpath(os.path.join(work, "Games", "Online2"))])
        check(rc == 4 and "built for" in o and not os.path.exists(os.path.join(work, "Games", "Online2")), "a changed hosted manifest is refused by the pin (exit 4)")
    finally:
        if server:
            server.kill()
            server.wait()
        shutil.rmtree(work, ignore_errors=True)
    print("installer_game_e2e: %d checks, %d failed" % (checks, len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
