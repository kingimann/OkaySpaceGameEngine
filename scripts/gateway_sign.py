#!/usr/bin/env python3
"""Sign a service-to-service request for OkayGateway's internal routes (docs/online/okay_gateway.md, "Internal").

Our own services (a relay, a dedicated server's tools, a scheduled job) call /v1/internal/... with an HMAC-SHA256 signature
over the request, a timestamp and a single-use nonce. This is the Python side of supabase/functions/okay-gateway/gwcrypto.ts
(canonicalRequest); the self-test checks both give the same signature for the same request.

  OKAY_GATEWAY_CALLER_SECRET=<base64url> python3 scripts/gateway_sign.py --caller relay --path /v1/internal/users/state \
      --body '{"user_id":"..."}' [--url https://<project>.supabase.co/functions/v1/okay-gateway] [--send]
      prints the four x-okay-* headers (or, with --send, sends the request and prints the answer)
  python3 scripts/gateway_sign.py --self-test

The secret comes only from the environment and is never printed. Written for OkaySpace from RFC 2104 (HMAC) and our own
canonical form; standard library only, no outside code.
"""
import argparse
import base64
import hashlib
import hmac
import os
import secrets
import sys
import time
import urllib.parse
import urllib.request

PREFIX = "OKAY-GW1-HMAC-SHA256"


def canonical_query(query: str) -> str:
    pairs = urllib.parse.parse_qsl(query, keep_blank_values=True)
    pairs.sort()
    # URLSearchParams.toString(): application/x-www-form-urlencoded, spaces as '+'
    return urllib.parse.urlencode(pairs, quote_via=urllib.parse.quote_plus, safe="*-._")


def canonical(caller: str, method: str, path: str, query: str, ts: str, nonce: str, body: bytes) -> str:
    return "\n".join([PREFIX, caller, method.upper(), path, canonical_query(query), ts, nonce, hashlib.sha256(body).hexdigest()])


def sign(caller: str, secret: bytes, method: str, path: str, query: str, body: bytes, ts: int, nonce: str) -> dict:
    text = canonical(caller, method, path, query, str(ts), nonce, body)
    return {"x-okay-caller": caller, "x-okay-timestamp": str(ts), "x-okay-nonce": nonce,
            "x-okay-signature": hmac.new(secret, text.encode(), hashlib.sha256).hexdigest()}


def b64url_decode(s: str) -> bytes:
    return base64.urlsafe_b64decode(s + "=" * (-len(s) % 4))


def self_test() -> int:
    # the same request gateway_test.ts signs ("internal: Python and TypeScript sign the same way")
    h = sign("relay", bytes([9]) * 32, "POST", "/v1/internal/users/state", "b=2&a=1",
             b'{"user_id":"11111111-1111-4111-8111-111111111111"}', 1800000000, "nonce-0123456789abcdef")
    want = "d957bf18385dec3194032a7c73c92baf72b44e6192a78cd9f14b1f3f6d2d5283"
    ok = h["x-okay-signature"] == want and canonical_query("b=2&a=1&a=0") == "a=0&a=1&b=2"
    print("gateway_sign self-test: " + ("passed" if ok else "FAILED"))
    return 0 if ok else 1


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--caller")
    ap.add_argument("--path", help="from /v1/..., with an optional ?query")
    ap.add_argument("--method", default="POST")
    ap.add_argument("--body", default="")
    ap.add_argument("--url", help="the gateway's address, up to /okay-gateway")
    ap.add_argument("--send", action="store_true")
    a = ap.parse_args()
    if a.self_test:
        return self_test()
    if not a.caller or not a.path or not a.path.startswith("/v1/"):
        ap.error("--caller and --path /v1/... are required")
    raw = os.environ.get("OKAY_GATEWAY_CALLER_SECRET", "")
    if not raw:
        ap.error("set OKAY_GATEWAY_CALLER_SECRET (base64url) in the environment")
    secret = b64url_decode(raw)
    path, _, query = a.path.partition("?")
    body = a.body.encode()
    headers = sign(a.caller, secret, a.method, path, query, body, int(time.time()), secrets.token_urlsafe(18))
    if not a.send:
        for k, v in headers.items():
            print(f"{k}: {v}")
        return 0
    if not a.url or not a.url.startswith("https://"):
        ap.error("--send needs --url https://...")
    req = urllib.request.Request(a.url.rstrip("/") + a.path, data=body or None, method=a.method,
                                 headers={**headers, **({"content-type": "application/json"} if body else {})})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            print(r.status, r.read(2000).decode("utf-8", "replace"))
            return 0
    except urllib.error.HTTPError as e:
        print(e.code, e.read(2000).decode("utf-8", "replace"))
        return 1


if __name__ == "__main__":
    sys.exit(main())
