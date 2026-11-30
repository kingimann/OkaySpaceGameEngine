#!/usr/bin/env python3
"""A tiny HTTP server on 127.0.0.1 for OkayInstaller's tests: range requests (RFC 9110: "Range: bytes=N-" gives 206 with
Content-Range, a start at or past the end gives 416 "bytes */size", If-Range with a different ETag gives the whole file with
200). Prints the port, then serves until killed.

  range_server.py <file>      serves that ONE file at every address (okayinstall_winprobe's WinHTTP check, stage 2)
  range_server.py <folder>    serves the files under the folder by path; 404 for anything else, and for any path that
                              leaves the folder (the installer program's online end-to-end test, stage 3)

Written for this repository (test only, never shipped)."""
import hashlib
import http.server
import os
import sys
import urllib.parse

ROOT = sys.argv[1]
FOLDER = os.path.isdir(ROOT)
ONE = None if FOLDER else open(ROOT, "rb").read()


def lookup(path):
    """The bytes for a request path, or None."""
    if not FOLDER:
        return ONE
    rel = urllib.parse.unquote(urllib.parse.urlsplit(path).path).lstrip("/")
    full = os.path.realpath(os.path.join(ROOT, *[p for p in rel.split("/") if p]))
    base = os.path.realpath(ROOT)
    if not full.startswith(base + os.sep) or not os.path.isfile(full):
        return None
    with open(full, "rb") as f:
        return f.read()


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        sys.stderr.write("range_server: " + (fmt % args) + " range=" + str(self.headers.get("Range")) + "\n")

    def do_GET(self):
        data = lookup(self.path)
        if data is None:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        etag = '"' + hashlib.sha256(data).hexdigest()[:16] + '"'
        start = 0
        rng = self.headers.get("Range")
        if_range = self.headers.get("If-Range")
        partial = False
        if rng and rng.startswith("bytes=") and rng.endswith("-") and (if_range is None or if_range == etag):
            start = int(rng[6:-1])
            partial = True
        if partial and start >= len(data):
            self.send_response(416)
            self.send_header("Content-Range", "bytes */%d" % len(data))
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        body = data[start:]
        self.send_response(206 if partial else 200)
        if partial:
            self.send_header("Content-Range", "bytes %d-%d/%d" % (start, len(data) - 1, len(data)))
        self.send_header("ETag", etag)
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
print(server.server_address[1], flush=True)
server.serve_forever()
