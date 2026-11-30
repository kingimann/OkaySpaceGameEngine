#!/usr/bin/env python3
"""No privileged secret in anything we ship (docs/online/okay_gateway.md, "Secrets stay on the server").

Scans files and folders (built programs, the Windows zip's folder, exported games, and the source folders that are compiled
into them) byte by byte for what must never leave the server: a Supabase service-role key (a JWT whose role is
service_role, or an sb_secret_ key), a Supabase management token (sbp_), a developer API key of our gateway (okk_), a
private key block, and assignments of the server-only settings (SUPABASE_SERVICE_ROLE_KEY, OKAY_GATEWAY_KEY_PEPPER,
OKAY_GATEWAY_CALLERS, OKAY_UPDATE_SIGNING_SEED, OKAY_TICKET_SEED, SUPABASE_ACCESS_TOKEN, SUPABASE_DB_PASSWORD) with a
value. The public URL and the publishable (sb_publishable_) or anon key may ship: row-level security protects the data.

  python3 scripts/check_shipped_secrets.py <file or folder> ...     exit 1 and one line per finding (never the value)
  python3 scripts/check_shipped_secrets.py --source                 the source folders that go into shipped programs
  python3 scripts/check_shipped_secrets.py --self-test              checks itself on made-up values

Written for OkaySpace from the formats' public descriptions (RFC 7519 for JWTs; Supabase's API key documentation for the
sb_ prefixes); no outside code. Standard library only.
"""
import base64
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# Folders whose files are compiled into, or copied next to, the programs people download (scripts/build-windows-dist.sh).
SOURCE_DIRS = ["engine", "launcher", "editor", "console", "player", "shared", "config", "examples", "okayui", "okayscript",
               "okayinput", "visualscript", "scripteditor", "browser", "platform", "installer", "assets", "dist"]
SKIP_DIRS = {".git", "node_modules", "__pycache__"}
MAX_FILE = 512 * 1024 * 1024

JWT = re.compile(rb"eyJ[A-Za-z0-9_-]{8,}\.(eyJ[A-Za-z0-9_-]{8,})\.[A-Za-z0-9_-]{8,}")
RULES = [
    ("a Supabase secret key (sb_secret_)", re.compile(rb"sb_secret_[A-Za-z0-9_-]{16,}")),
    ("a Supabase management token (sbp_)", re.compile(rb"sbp_[0-9a-f]{40}")),
    ("an OkayGateway developer API key", re.compile(rb"okk_[a-z0-9]{12}_[A-Za-z0-9_-]{43}")),
    ("a private key block", re.compile(rb"-----BEGIN (?:RSA |EC |DSA |OPENSSH |ENCRYPTED )?PRIVATE KEY-----")),
    ("a GitHub token", re.compile(rb"(?:ghp|gho|ghs|ghu)_[A-Za-z0-9]{36}|github_pat_[A-Za-z0-9_]{60,}")),
    ("a server-only setting with a value", re.compile(
        rb"(?:SUPABASE_SERVICE_ROLE_KEY|SUPABASE_SERVICE_KEY|OKAY_GATEWAY_KEY_PEPPER|OKAY_GATEWAY_CALLERS|OKAY_UPDATE_SIGNING_SEED"
        rb"|OKAY_TICKET_SEED|SUPABASE_ACCESS_TOKEN|SUPABASE_DB_PASSWORD)[\"']?\s*[=:]\s*[\"']?[A-Za-z0-9_+/.{-]{20,}")),
]
ALLOW_MARK = b"lint-allow: secret"


def jwt_role(payload_b64: bytes):
    try:
        pad = b"=" * (-len(payload_b64) % 4)
        data = json.loads(base64.urlsafe_b64decode(payload_b64 + pad))
        return data.get("role") if isinstance(data, dict) else None
    except Exception:
        return None


def scan_bytes(data: bytes):
    """[(offset, what)] for every finding in one file's bytes."""
    out = []
    for m in JWT.finditer(data):
        role = jwt_role(m.group(1))
        if role not in (None, "anon", "authenticated"):
            out.append((m.start(), f"a JWT with role {role!s:.20}"))
    for what, rx in RULES:
        for m in rx.finditer(data):
            line_start = data.rfind(b"\n", 0, m.start()) + 1
            line_end = data.find(b"\n", m.end())
            if ALLOW_MARK in data[line_start:line_end if line_end >= 0 else len(data)]:
                continue
            out.append((m.start(), what))
    return out


def walk(paths):
    for p in paths:
        if os.path.isfile(p):
            yield p
            continue
        for d, dirs, files in os.walk(p):
            dirs[:] = [x for x in dirs if x not in SKIP_DIRS]
            for f in files:
                yield os.path.join(d, f)


def scan(paths):
    findings = []
    n = 0
    for f in walk(paths):
        try:
            if os.path.getsize(f) > MAX_FILE:
                continue
            with open(f, "rb") as fh:
                data = fh.read()
        except OSError:
            continue
        n += 1
        for off, what in scan_bytes(data):
            findings.append((f, off, what))
    return n, findings


def self_test():
    def b64(o):
        return base64.urlsafe_b64encode(json.dumps(o).encode()).rstrip(b"=")
    hdr = b64({"alg": "HS256", "typ": "JWT"})
    service = hdr + b"." + b64({"role": "service_role", "iss": "supabase"}) + b".c2lnbmF0dXJlLXZhbHVl"
    anon = hdr + b"." + b64({"role": "anon", "iss": "supabase"}) + b".c2lnbmF0dXJlLXZhbHVl"
    cases = [
        (b"\x00\x01key=" + service + b"\x00", 1, "a service-role JWT inside binary bytes"),
        (b"apikey: " + anon, 0, "the anon JWT may ship"),
        (b"sb_publishable_VYrh0rGNcTNTJRe1CovsoA_sP9ia4yn", 0, "the publishable key may ship"),
        (b"x sb_secret_" + b"A" * 30 + b" y", 1, "an sb_secret_ key"),
        (b"token sbp_" + b"0" * 40, 1, "a management token"),
        (b"okk_abcdefghijkl_" + b"Q" * 43, 1, "a gateway API key"),
        (b"-----BEGIN " + b"PRIVATE KEY-----\nMII", 1, "a private key"),
        (b"SUPABASE_SERVICE_ROLE_KEY=" + b"x" * 40, 1, "a server-only setting with a value"),
        (b'getenv("SUPABASE_SERVICE_ROLE_KEY")', 0, "the setting's name alone"),
        (b"sb_secret_" + b"B" * 30 + b"  // lint-allow: secret (made up)", 0, "an allowed test value"),
        (b"okk_<id>_<secret>", 0, "the key format in a doc"),
    ]
    bad = 0
    for data, want, what in cases:
        got = len(scan_bytes(data))
        if got != want:
            bad += 1
            print(f"FAIL: {what}: {got} finding(s), want {want}")
    print(f"check_shipped_secrets self-test: {len(cases) - bad}/{len(cases)} passed")
    return 1 if bad else 0


def main(argv):
    if argv[:1] == ["--self-test"]:
        return self_test()
    if argv[:1] == ["--source"]:
        paths = [os.path.join(ROOT, d) for d in SOURCE_DIRS if os.path.isdir(os.path.join(ROOT, d))]
    else:
        paths = argv
    if not paths:
        print(__doc__)
        return 2
    n, findings = scan(paths)
    for f, off, what in findings:
        print(f"::error file={os.path.relpath(f, ROOT) if f.startswith(ROOT) else f}::{what} at byte {off} (value not shown). "
              "Privileged secrets stay in the server's environment (docs/online/okay_gateway.md).")
    print(f"check_shipped_secrets: {n} files, {len(findings)} finding(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
