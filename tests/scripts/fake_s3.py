#!/usr/bin/env python3
"""A fake of the part of the Amazon S3 REST API the publish scripts use (PutObject, DeleteObject, GetObject), for tests. Loopback only;
nothing leaves this machine. Path style: /<bucket>/<key>.

  fake_s3.py --root DIR --log FILE --key-id ID --port-file FILE [--control FILE]

Objects are plain files under DIR/<bucket>/<key>. Every request is appended to --log as "<METHOD> /<bucket>/<key> <status>" (headers and
bodies are never logged). A request is refused with 403 unless it carries a SigV4 Authorization header for --key-id that signs host,
x-amz-content-sha256 and x-amz-date, and a PutObject is refused with 400 when x-amz-content-sha256 is not the body's SHA-256 (the
signature itself is checked against AWS's published examples in tests/scripts/test_s3_storage.py, not here).

--control names an optional JSON file, read on every request: {"put_status": 500} answers every PutObject with that status.
"""
import argparse
import hashlib
import http.server
import json
import os
import threading
import urllib.parse


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def _send(self, status, body=b""):
        with self.server.lock:
            with open(self.server.log, "a", encoding="utf-8") as f:
                f.write("%s %s %d\n" % (self.command, self.path.split("?")[0], status))
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def _file(self):
        rel = urllib.parse.unquote(self.path.split("?")[0]).lstrip("/")
        if not rel or ".." in rel.split("/"):
            return None
        return os.path.join(self.server.root, rel)

    def _control(self):
        try:
            with open(self.server.control, encoding="utf-8") as f:
                return json.load(f)
        except (OSError, ValueError, TypeError):
            return {}

    def _signed(self):
        a = self.headers.get("Authorization") or ""
        return (a.startswith("AWS4-HMAC-SHA256 Credential=%s/" % self.server.key_id) and
                "host;" in a and "x-amz-content-sha256" in a and "x-amz-date" in a and self.headers.get("x-amz-date"))

    def do_PUT(self):
        n = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(n) if n else b""
        if not self._signed():
            return self._send(403)
        if hashlib.sha256(body).hexdigest() != self.headers.get("x-amz-content-sha256"):
            return self._send(400)
        status = int(self._control().get("put_status", 200))
        path = self._file()
        if path is None:
            return self._send(400)
        if status == 200:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as f:
                f.write(body)
        self._send(status)

    def do_DELETE(self):
        if not self._signed():
            return self._send(403)
        path = self._file()
        if path and os.path.isfile(path):
            os.remove(path)
        self._send(204)

    def do_GET(self):
        if not self._signed():
            return self._send(403)
        path = self._file()
        if not path or not os.path.isfile(path):
            return self._send(404)
        with open(path, "rb") as f:
            self._send(200, f.read())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--log", required=True)
    ap.add_argument("--key-id", required=True)
    ap.add_argument("--port-file", required=True)
    ap.add_argument("--control", default="")
    a = ap.parse_args()
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    srv.root, srv.log, srv.key_id, srv.control, srv.lock = a.root, a.log, a.key_id, a.control, threading.Lock()
    os.makedirs(a.root, exist_ok=True)
    with open(a.port_file + ".tmp", "w") as f:
        f.write(str(srv.server_address[1]))
    os.replace(a.port_file + ".tmp", a.port_file)
    srv.serve_forever()


if __name__ == "__main__":
    main()
