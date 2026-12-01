#!/usr/bin/env python3
"""Copy published files to Amazon S3 (the move to AWS, docs/platform/okay_backend.md section 20). Standard library only.

The release and test-build publishers (scripts/publish-supabase*.sh, through okay_s3_mirror in scripts/storage-bucket.sh) call this after
each Supabase upload while the move is on, so S3 gets the same files under the same names: an object "<path>" of the Supabase bucket
"<bucket>" is the key "<bucket>/<path>" in the public S3 bucket (the layout okay/Backend/Aws.hpp reads, and CloudFront serves as
"<cdn>/<bucket>/<path>").

  s3_storage.py ready                     exit 0 when keys and a region and bucket are known (prints nothing)
  s3_storage.py where                     "s3://<bucket> (<region>)" for the logs (never a key)
  s3_storage.py put --file F --key K [--type T] [--cache N]
  s3_storage.py delete --key K [--key K ...]

Settings, first one found wins:
  keys      AWS_ACCESS_KEY_ID, AWS_SECRET_ACCESS_KEY, AWS_SESSION_TOKEN (environment only: GitHub secrets in CI; never a file, never printed)
  region    OKAY_S3_REGION, AWS_REGION, else "region" under "aws" in config/backend.json
  bucket    OKAY_S3_BUCKET, else "publicBucket" under "aws" in config/backend.json
  endpoint  OKAY_S3_ENDPOINT (tests: a loopback fake, path style "<endpoint>/<bucket>/<key>"); default https://<bucket>.s3.<region>.amazonaws.com

Signing is AWS Signature Version 4, written from AWS's public documentation ("Create a signed AWS API request", the S3 API reference)
with Python's own hmac and hashlib; tests/scripts/test_s3_storage.py checks it against AWS's published examples. It is the scripts'
copy of what engine/include/okay/Backend/Aws.hpp does for the programs (the publish runners have no built okay program).
No AWS SDK or CLI is used (CLAUDE.md rule 19a).
"""
import argparse
import datetime
import hashlib
import hmac
import json
import os
import string
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UNRESERVED = frozenset(string.ascii_letters + string.digits + "-._~")   # RFC 3986 unreserved characters


def uri_encode(s, encode_slash):
    """AWS's UriEncode: every byte but A-Z a-z 0-9 - . _ ~ as %XX (capital hex); "/" kept unless encode_slash."""
    out = []
    for b in s.encode("utf-8"):
        c = chr(b)
        if c in UNRESERVED or (c == "/" and not encode_slash):
            out.append(c)
        else:
            out.append("%%%02X" % b)
    return "".join(out)


def amz_date(unix_seconds):
    return datetime.datetime.fromtimestamp(int(unix_seconds), datetime.timezone.utc).strftime("%Y%m%dT%H%M%SZ")


def canonical_query(raw):
    params = []
    for part in raw.split("&") if raw else []:
        if not part:
            continue
        k, _, v = part.partition("=")
        params.append((uri_encode(urllib.parse.unquote(k), True), uri_encode(urllib.parse.unquote(v), True)))
    params.sort()
    return "&".join("%s=%s" % kv for kv in params)


def _hmac(key, msg):
    return hmac.new(key, msg.encode("utf-8"), hashlib.sha256).digest()


def signing_key(secret, date8, region, service):
    k = _hmac(("AWS4" + secret).encode("utf-8"), date8)
    k = _hmac(k, region)
    k = _hmac(k, service)
    return _hmac(k, "aws4_request")


def sign(method, url, headers, payload_hash, access_key, secret, region, service, now, session_token="", content_sha_header=True):
    """Return the headers (a list of (name, value)) with x-amz-date, x-amz-content-sha256 (S3), the token and Authorization added.
    Every header given is signed, plus host. Also returns the canonical request (tests compare it with AWS's examples)."""
    amz = amz_date(now)
    headers = [(n, v) for n, v in headers if n.lower() not in ("authorization", "x-amz-date", "x-amz-content-sha256", "x-amz-security-token")]
    headers.append(("x-amz-date", amz))
    if content_sha_header:
        headers.append(("x-amz-content-sha256", payload_hash))
    if session_token:
        headers.append(("x-amz-security-token", session_token))
    u = urllib.parse.urlsplit(url)
    canon = {}
    for n, v in headers:
        name = n.strip().lower()
        value = " ".join(v.split())
        canon[name] = canon[name] + "," + value if name in canon else value
    canon.setdefault("host", u.netloc)
    names = sorted(canon)
    signed = ";".join(names)
    creq = "\n".join([method, u.path or "/", canonical_query(u.query), "".join("%s:%s\n" % (n, canon[n]) for n in names), signed, payload_hash])
    scope = "%s/%s/%s/aws4_request" % (amz[:8], region, service)
    sts = "AWS4-HMAC-SHA256\n%s\n%s\n%s" % (amz, scope, hashlib.sha256(creq.encode("utf-8")).hexdigest())
    sig = hmac.new(signing_key(secret, amz[:8], region, service), sts.encode("utf-8"), hashlib.sha256).hexdigest()
    headers.append(("Authorization", "AWS4-HMAC-SHA256 Credential=%s/%s, SignedHeaders=%s, Signature=%s" % (access_key, scope, signed, sig)))
    return headers, creq


def presign(method, url, access_key, secret, region, service, now, expires, session_token=""):
    amz = amz_date(now)
    scope = "%s/%s/%s/aws4_request" % (amz[:8], region, service)
    u = urllib.parse.urlsplit(url)
    q = u.query
    add = [("X-Amz-Algorithm", "AWS4-HMAC-SHA256"), ("X-Amz-Credential", access_key + "/" + scope), ("X-Amz-Date", amz),
           ("X-Amz-Expires", str(expires))]
    if session_token:
        add.append(("X-Amz-Security-Token", session_token))
    add.append(("X-Amz-SignedHeaders", "host"))
    for k, v in add:
        q += ("&" if q else "") + k + "=" + uri_encode(v, True)
    creq = "\n".join([method, u.path or "/", canonical_query(q), "host:%s\n" % u.netloc, "host", "UNSIGNED-PAYLOAD"])
    sts = "AWS4-HMAC-SHA256\n%s\n%s\n%s" % (amz, scope, hashlib.sha256(creq.encode("utf-8")).hexdigest())
    sig = hmac.new(signing_key(secret, amz[:8], region, service), sts.encode("utf-8"), hashlib.sha256).hexdigest()
    return "%s://%s%s?%s&X-Amz-Signature=%s" % (u.scheme, u.netloc, u.path, q, sig)


def settings():
    aws = {}
    try:
        with open(os.path.join(ROOT, "config", "backend.json"), encoding="utf-8") as f:
            aws = json.load(f).get("aws") or {}
    except (OSError, ValueError, AttributeError):
        aws = {}
    region = os.environ.get("OKAY_S3_REGION") or os.environ.get("AWS_REGION") or aws.get("region") or ""
    bucket = os.environ.get("OKAY_S3_BUCKET") or aws.get("publicBucket") or ""
    return {
        "key": os.environ.get("AWS_ACCESS_KEY_ID", ""),
        "secret": os.environ.get("AWS_SECRET_ACCESS_KEY", ""),
        "token": os.environ.get("AWS_SESSION_TOKEN", ""),
        "region": region,
        "bucket": bucket,
        "endpoint": os.environ.get("OKAY_S3_ENDPOINT", "").rstrip("/"),
    }


def object_url(s, key):
    path = uri_encode(key, False)
    if s["endpoint"]:
        return "%s/%s/%s" % (s["endpoint"], s["bucket"], path)
    return "https://%s.s3.%s.amazonaws.com/%s" % (s["bucket"], s["region"], path)


def file_sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def send(s, method, key, body_path=None, extra=()):
    """One signed request, tried up to 3 times when there is no answer or a 5xx. Returns the status (0 = no answer) and a short reason."""
    url = object_url(s, key)
    payload = file_sha256(body_path) if body_path else hashlib.sha256(b"").hexdigest()
    last = (0, "no answer")
    for attempt in range(3):
        headers, _ = sign(method, url, list(extra), payload, s["key"], s["secret"], s["region"], "s3", time.time(), s["token"])
        data = open(body_path, "rb") if body_path else None
        try:
            req = urllib.request.Request(url, data=data, method=method)
            for n, v in headers:
                req.add_header(n, v)
            if body_path:
                req.add_header("Content-Length", str(os.path.getsize(body_path)))
            with urllib.request.urlopen(req, timeout=300) as r:
                return r.status, ""
        except urllib.error.HTTPError as e:
            last = (e.code, e.read(300).decode("utf-8", "replace"))
            if e.code < 500:
                return last
        except (urllib.error.URLError, OSError) as e:
            last = (0, str(getattr(e, "reason", e)))
        finally:
            if data:
                data.close()
        time.sleep(1 + attempt)
    return last


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("ready")
    sub.add_parser("where")
    p = sub.add_parser("put")
    p.add_argument("--file", required=True)
    p.add_argument("--key", required=True)
    p.add_argument("--type", default="application/octet-stream")
    p.add_argument("--cache", type=int, default=-1)
    d = sub.add_parser("delete")
    d.add_argument("--key", action="append", required=True)
    a = ap.parse_args(argv)
    s = settings()
    ok = bool(s["key"] and s["secret"] and s["region"] and s["bucket"])
    if a.cmd == "ready":
        return 0 if ok else 1
    if a.cmd == "where":
        print("s3://%s (%s)" % (s["bucket"], s["region"]) if ok else "not set up")
        return 0 if ok else 1
    if not ok:
        print("s3_storage: not set up (AWS_ACCESS_KEY_ID / AWS_SECRET_ACCESS_KEY, a region and a bucket are needed)", file=sys.stderr)
        return 1
    if a.cmd == "put":
        extra = [("Content-Type", a.type)]
        if a.cache >= 0:
            extra.append(("Cache-Control", "max-age=%d" % a.cache))
        code, why = send(s, "PUT", a.key, a.file, extra)
        if code != 200:
            print("s3_storage: PUT %s answered %s %s" % (a.key, code or "nothing", why[:200]), file=sys.stderr)
            return 1
        return 0
    bad = 0
    for key in a.key:
        code, why = send(s, "DELETE", key)
        if code not in (200, 204):
            print("s3_storage: DELETE %s answered %s %s" % (key, code or "nothing", why[:200]), file=sys.stderr)
            bad = 1
    return bad


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
