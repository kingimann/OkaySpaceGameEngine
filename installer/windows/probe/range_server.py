#!/usr/bin/env python3
"""A tiny HTTP server on 127.0.0.1 for okayinstall_winprobe's WinHTTP check: serves ONE file with range requests
(RFC 9110: "Range: bytes=N-" gives 206 with Content-Range, a start at or past the end gives 416 "bytes */size",
If-Range with a different ETag gives the whole file with 200). Prints the port, then serves until killed.
Usage: range_server.py <file>. Written for this repository (test only, never shipped)."""
import hashlib
import http.server
import sys

DATA = open(sys.argv[1], "rb").read()
ETAG = '"' + hashlib.sha256(DATA).hexdigest()[:16] + '"'


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        sys.stderr.write("range_server: " + (fmt % args) + " range=" + str(self.headers.get("Range")) + "\n")

    def do_GET(self):
        start = 0
        rng = self.headers.get("Range")
        if_range = self.headers.get("If-Range")
        partial = False
        if rng and rng.startswith("bytes=") and rng.endswith("-") and (if_range is None or if_range == ETAG):
            start = int(rng[6:-1])
            partial = True
        if partial and start >= len(DATA):
            self.send_response(416)
            self.send_header("Content-Range", "bytes */%d" % len(DATA))
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        body = DATA[start:]
        self.send_response(206 if partial else 200)
        if partial:
            self.send_header("Content-Range", "bytes %d-%d/%d" % (start, len(DATA) - 1, len(DATA)))
        self.send_header("ETag", ETAG)
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


server = http.server.HTTPServer(("127.0.0.1", 0), Handler)
print(server.server_address[1], flush=True)
server.serve_forever()
