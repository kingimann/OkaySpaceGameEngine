#!/usr/bin/env python3
"""OkayInstaller's payloads: the schema 2 manifest of a release folder, and the OKPK container (docs/engine/okayinstaller_app.md).

  okayinstaller_pack.py manifest --dist build-win-dist --version 2.905.0 [--channel stable] --out install-manifest.json
  okayinstaller_pack.py pack --dist build-win-dist --manifest install-manifest.json --out payload.okpk [--deflate] [--licence L]
  okayinstaller_pack.py offline --dist build-win-dist --manifest install-manifest.json --installer OkayInstaller.exe
                                --out OkaySpace-Offline-Installer.exe [--deflate] [--licence L]
  okayinstaller_pack.py list payload.okpk          check a container (every entry's size and SHA-256) and list it
  okayinstaller_pack.py --self-test

The manifest is schema 2 (installer/core Manifest.hpp): the product, the channel and the components. OkaySpace's components,
by place in the release: Tools/ is the editor and its programs (required), examples/ the example scenes, Assets/ the starter
textures and font, xbox-src/ the experimental Xbox build sources (all three optional, chosen by default, so a default install
has what the zip has), and everything else the launcher (required). The files and the rules for names are
scripts/install_manifest.py's (imported, not repeated). The release's own install-manifest.json stays schema 1, because the
launcher's Verify files reads schema 1 only (launcher/InstallVerify.cpp).

The container: "OKPKDATA", the entries back to back (stored, or raw DEFLATE with --deflate when that is smaller), a JSON
index, and a 64-byte trailer ("OKPKEND1", the container's length, the index's offset and size, the index's SHA-256). An offline
installer is OkayInstaller.exe with the container appended. The C++ reader is installer/app/src/Container.cpp. Our own format;
DEFLATE from Python's zlib module (a build tool on the build machine; nothing of it ships).
"""
import argparse
import hashlib
import json
import os
import shutil
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import install_manifest as im  # noqa: E402  (the release's file rules: safe names, user data, SHA-256)

START = b"OKPKDATA"
END = b"OKPKEND1"
TRAILER = 64
MANIFEST_NAME = "install-manifest.json"
LICENCE_NAME = "LICENCE.txt"

# OkaySpace's components (see the top of the file), in the order the installer shows them.
COMPONENTS = [
    {"id": "launcher", "name": "Launcher", "description": "OkaySpace.exe: sign in, create and play games.", "required": True, "default": True},
    {"id": "editor", "name": "Editor and tools", "description": "The editor, the player, the Script Editor, Visual Script, the Browser and the command line (Tools).", "required": True, "default": True},
    {"id": "examples", "name": "Example scenes", "description": "Scenes to open in the editor and try (examples).", "required": False, "default": True},
    {"id": "assets", "name": "Starter assets", "description": "Starter textures and a font for new projects (Assets).", "required": False, "default": True},
    {"id": "xbox", "name": "Xbox build sources (experimental)", "description": "Only needed for the editor's experimental Xbox button (xbox-src).", "required": False, "default": True},
]


def component_of(rel):
    low = rel.lower()
    if low.startswith("tools/"):
        return "editor"
    if low.startswith("examples/"):
        return "examples"
    if low.startswith("assets/"):
        return "assets"
    if low.startswith("xbox-src/"):
        return "xbox"
    return "launcher"


def make_manifest(dist, version, channel="stable", product="okayspace", name="OkaySpace"):
    if channel not in ("stable", "beta", "experimental"):
        raise ValueError("bad channel %r" % channel)
    m1, skipped = im.build(dist, version)
    files = []
    for e in m1["files"]:
        f = {"path": e["path"], "size": e["size"], "sha256": e["sha256"], "component": component_of(e["path"])}
        if "source" in e:
            f["source"] = e["source"]
        files.append(f)
    used = {f["component"] for f in files}
    comps = [c for c in COMPONENTS if c["id"] in used]
    m = {"schema": 2, "kind": "okay-install", "product": product, "name": name, "version": version, "channel": channel,
         "components": comps, "files": files}
    return m, skipped


def _sha(data):
    return hashlib.sha256(data).hexdigest()


def write_container(out, entries, deflate=False, prefix=None):
    """entries: [(name, path on disk)]. Writes `out` (prefix's bytes first when given). Returns the index."""
    names = set()
    tmp = out + ".okaytmp"
    with open(tmp, "wb") as f:
        if prefix:
            with open(prefix, "rb") as p:
                shutil.copyfileobj(p, f, 1 << 20)
        base = f.tell()
        f.write(START)
        index = []
        for name, path in entries:
            if not im.safe_rel_path(name):
                raise ValueError("unsafe entry name %r" % name)
            if name.lower() in names:
                raise ValueError("entry %r twice" % name)
            names.add(name.lower())
            with open(path, "rb") as src:
                raw = src.read()
            data, method = raw, "store"
            if deflate and raw:
                c = zlib.compressobj(9, zlib.DEFLATED, -15)
                packed = c.compress(raw) + c.flush()
                if len(packed) < len(raw):
                    data, method = packed, "deflate"
            index.append({"name": name, "offset": f.tell() - base, "size": len(data), "rawSize": len(raw), "method": method,
                          "sha256": _sha(raw)})
            f.write(data)
        idx = json.dumps({"format": "okpk", "version": 1, "entries": index}, indent=1).encode("utf-8")
        index_offset = f.tell() - base
        f.write(idx)
        length = index_offset + len(idx) + TRAILER
        f.write(END + struct.pack("<QQQ", length, index_offset, len(idx)) + hashlib.sha256(idx).digest())
    os.replace(tmp, out)
    return index


def read_container(path):
    """Check a container like the C++ reader does; returns [(entry, raw bytes)]."""
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < TRAILER + 8 or data[-TRAILER:-TRAILER + 8] != END:
        raise ValueError("no payload in %s" % path)
    length, index_offset, index_size = struct.unpack("<QQQ", data[-TRAILER + 8:-TRAILER + 32])
    if length < 8 + TRAILER or length > len(data):
        raise ValueError("the payload's length is wrong")
    start = len(data) - length
    if data[start:start + 8] != START:
        raise ValueError("the start marker is missing")
    if index_offset < 8 or index_offset + index_size > length - TRAILER:
        raise ValueError("the index is outside the payload")
    idx = data[start + index_offset:start + index_offset + index_size]
    if hashlib.sha256(idx).digest() != data[-32:]:
        raise ValueError("the index does not match its SHA-256")
    j = json.loads(idx.decode("utf-8"))
    if j.get("format") != "okpk" or j.get("version") != 1:
        raise ValueError("not an OKPK 1 container")
    out = []
    for e in j["entries"]:
        if not im.safe_rel_path(e["name"]) or e["offset"] < 8 or e["offset"] + e["size"] > index_offset:
            raise ValueError("bad entry %r" % e.get("name"))
        blob = data[start + e["offset"]:start + e["offset"] + e["size"]]
        raw = blob if e["method"] == "store" else zlib.decompress(blob, -15)
        if len(raw) != e["rawSize"] or _sha(raw) != e["sha256"]:
            raise ValueError("entry %r does not match its SHA-256" % e["name"])
        out.append((e, raw))
    return out


def entries_for(dist, manifest_path, licence=None):
    with open(manifest_path, "r", encoding="utf-8") as f:
        m = json.load(f)
    ents = [(MANIFEST_NAME, manifest_path)]
    if licence:
        ents.append((LICENCE_NAME, licence))
    for e in m["files"]:
        ents.append((e["path"], os.path.join(dist, *e["path"].split("/"))))   # entries are named by install path
    return ents


def _cmd(a):
    if a.cmd == "manifest":
        m, skipped = make_manifest(a.dist, a.version, a.channel, a.product, a.name)
        for s in skipped:
            sys.stderr.write("okayinstaller_pack: left out %s (user data on an install)\n" % s)
        with open(a.out, "w", encoding="utf-8") as f:
            json.dump(m, f, indent=1)
            f.write("\n")
        sizes = {}
        for f in m["files"]:
            sizes[f["component"]] = sizes.get(f["component"], 0) + f["size"]
        print("okayinstaller_pack: %d files -> %s (%s)" % (len(m["files"]), a.out, ", ".join("%s %d bytes" % kv for kv in sorted(sizes.items()))))
        return 0
    if a.cmd in ("pack", "offline"):
        ents = entries_for(a.dist, a.manifest, a.licence)
        prefix = a.installer if a.cmd == "offline" else None
        idx = write_container(a.out, ents, a.deflate, prefix)
        raw = sum(e["rawSize"] for e in idx)
        stored = sum(e["size"] for e in idx)
        print("okayinstaller_pack: %d entries, %d bytes (%d stored) -> %s" % (len(idx), raw, stored, a.out))
        return 0
    if a.cmd == "list":
        for e, _ in read_container(a.path):
            print("%-8s %12d %12d  %s" % (e["method"], e["rawSize"], e["size"], e["name"]))
        return 0
    return 2


def _self_test():
    fails = []

    def check(c, what):
        if not c:
            fails.append(what)

    with tempfile.TemporaryDirectory() as d:
        dist = os.path.join(d, "dist")

        def put(rel, data):
            p = os.path.join(dist, *rel.split("/"))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(data)
        put("OkaySpace.exe", b"MZ" + b"L" * 5000)
        put("Tools/OkayEngine.exe", b"MZ" + bytes(range(256)) * 40)
        put("examples/boat/boat_lake.okayscene", b"{}")
        put("Assets/Textures/grass.png", b"\x89PNG" + b"\x00" * 100)
        put("README.txt", b"read me")
        m, _ = make_manifest(dist, "2.905.0")
        byp = {f["path"]: f for f in m["files"]}
        check(m["schema"] == 2 and m["kind"] == "okay-install" and m["product"] == "okayspace" and m["channel"] == "stable", "header")
        check([c["id"] for c in m["components"]] == ["launcher", "editor", "examples", "assets"], "components %r" % m["components"])
        check(byp["Tools/OkayEngine.exe"]["component"] == "editor" and byp["README.txt"]["component"] == "launcher", "parts")
        check(byp["examples/boat/boat_lake.okayscene"]["component"] == "examples" and byp["Tools/OkayEngine.exe"]["source"] == "OkayEngine.exe", "source")
        mp = os.path.join(d, "m.json")
        with open(mp, "w") as f:
            json.dump(m, f)
        for deflate in (False, True):
            out = os.path.join(d, "p.okpk")
            idx = write_container(out, entries_for(dist, mp), deflate)
            got = {e["name"]: (e, raw) for e, raw in read_container(out)}
            check(set(got) == {MANIFEST_NAME, "OkaySpace.exe", "Tools/OkayEngine.exe", "examples/boat/boat_lake.okayscene",
                               "Assets/Textures/grass.png", "README.txt"}, "names %r" % sorted(got))
            check(got["OkaySpace.exe"][1] == b"MZ" + b"L" * 5000, "bytes")
            check((got["OkaySpace.exe"][0]["method"] == "deflate") == deflate, "method")
            check(all(e["offset"] >= 8 for e in idx), "offsets")
        # appended to a program
        prog = os.path.join(d, "prog.exe")
        with open(prog, "wb") as f:
            f.write(b"MZprogram" * 100)
        off = os.path.join(d, "off.exe")
        write_container(off, entries_for(dist, mp), True, prog)
        with open(off, "rb") as f:
            check(f.read(900) == b"MZprogram" * 100, "prefix kept")
        check(len(read_container(off)) == 6, "appended read")
        # damage: a flipped byte in an entry, or in the index
        with open(off, "rb") as f:
            b = bytearray(f.read())
        b[905] ^= 1
        bad = os.path.join(d, "bad.exe")
        with open(bad, "wb") as f:
            f.write(b)
        try:
            read_container(bad)
            check(False, "damaged entry accepted")
        except (ValueError, zlib.error):
            pass
        b[905] ^= 1
        b[-40] ^= 1
        with open(bad, "wb") as f:
            f.write(b)
        try:
            read_container(bad)
            check(False, "damaged index accepted")
        except ValueError:
            pass
        try:
            write_container(os.path.join(d, "x.okpk"), [("../evil", prog)])
            check(False, "unsafe name accepted")
        except ValueError:
            pass
        try:
            make_manifest(dist, "2.905.0", "nightly")
            check(False, "bad channel accepted")
        except ValueError:
            pass
    if fails:
        for f in fails:
            print("FAIL: " + f)
        return 1
    print("okayinstaller_pack self-test: ok")
    return 0


def main(argv):
    if argv[1:] == ["--self-test"]:
        return _self_test()
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd")
    m = sub.add_parser("manifest")
    m.add_argument("--dist", required=True)
    m.add_argument("--version", required=True)
    m.add_argument("--channel", default="stable")
    m.add_argument("--product", default="okayspace")
    m.add_argument("--name", default="OkaySpace")
    m.add_argument("--out", required=True)
    for name in ("pack", "offline"):
        p = sub.add_parser(name)
        p.add_argument("--dist", required=True)
        p.add_argument("--manifest", required=True)
        p.add_argument("--out", required=True)
        p.add_argument("--deflate", action="store_true")
        p.add_argument("--licence")
        if name == "offline":
            p.add_argument("--installer", required=True)
    ls = sub.add_parser("list")
    ls.add_argument("path")
    a = ap.parse_args(argv[1:])
    if not a.cmd:
        ap.print_help()
        return 2
    try:
        return _cmd(a)
    except (ValueError, OSError, KeyError) as e:
        sys.stderr.write("okayinstaller_pack: %s\n" % e)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
