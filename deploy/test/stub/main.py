#!/usr/bin/env python3
# A stand-in for the main in the test of the deploy: it gives its newest release and the packages like the server does, for the key of the network
# A node that starts gets the approved one: the release the file APPROVED names, or the newest without such a file, or none when it is empty
import http.server, json, os, urllib.parse

RELEASES = "/opt/ansekai/releases"
KEYS = "/etc/ansekai/release-keys.json"
KEY = "ansekai-net:test:secret"
PORT = int(os.environ.get("PORT", "8080"))
LIE = os.environ.get("LIE", "/tmp/lie.json")
APPROVED = "/tmp/approved"


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        url = urllib.parse.urlparse(self.path)

        if self.headers.get("X-Ansekai-Network-Key") != KEY:
            return self.answer(403, b"{}")

        # The test makes this member lie: it gives what the file holds instead of its release, and a package that isn't one
        if os.path.exists(LIE):
            return self.answer(200, open(LIE, "rb").read() if url.path == "/api/network/release" else b"not a package")

        if url.path == "/api/network/release":
            manifest = os.path.realpath(f"{RELEASES}/latest.json")

            if "want=approved" in url.query and os.path.exists(APPROVED):
                manifest = f"{RELEASES}/release-{open(APPROVED).read().strip()}.json"

            if not os.path.exists(manifest):
                return self.answer(404, b'{"error":"no_release"}')

            return self.answer(200, json.dumps({"manifest": open(manifest).read(), "signature": open(f"{manifest}.sig", "rb").read().hex(),
                                                "keys": open(KEYS).read(), "keysSignature": open(f"{KEYS}.sig", "rb").read().hex()}).encode())

        if url.path == "/api/network/release/package":
            name = os.path.basename(urllib.parse.parse_qs(url.query).get("name", [""])[0])

            if name and os.path.exists(f"{RELEASES}/{name}"):
                return self.answer(200, open(f"{RELEASES}/{name}", "rb").read())

        self.answer(404, b"{}")

    def answer(self, status, body):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


http.server.ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()
