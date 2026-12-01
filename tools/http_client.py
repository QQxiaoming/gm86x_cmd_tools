#!/usr/bin/env python3
"""Local web client for the gm86x HTTP service."""

import argparse
import http.client
import http.server
import json
import re
import secrets
from pathlib import Path
from urllib.parse import urlsplit


MAX_UPLOAD = 16 * 1024 * 1024
MAX_JSON = 65536
JOB_PATH = re.compile(
    r"/jobs(?:/[0-9a-f]{32}(?:/run|/control|/files(?:/[A-Za-z0-9_][A-Za-z0-9_.-]{0,127}"
    r"(?:/chunks/[0-9]{1,16})?)?)?)?\Z"
)


class ClientServer(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, port, device):
        super().__init__(("127.0.0.1", port), Handler)
        self.device = device
        self.token = secrets.token_urlsafe(32)
        self.page = (Path(__file__).with_name("http_client.html").read_text(encoding="utf-8")
                     .replace("__CLIENT_TOKEN__", self.token).encode("utf-8"))
        self.recorder = (Path(__file__).with_name("aec_record.html").read_text(encoding="utf-8")
                         .replace("__CLIENT_TOKEN__", self.token).encode("utf-8"))
        self.viewer = Path(__file__).with_name("aec_viewer.html").read_bytes()


class Handler(http.server.BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(15)

    def response(self, status, data, content_type="application/json"):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        self.wfile.write(data)

    def error_json(self, status, message):
        self.response(status, json.dumps({"error": message}).encode())

    def dispatch(self):
        if self.headers.get("Host") != f"127.0.0.1:{self.server.server_port}":
            self.error_json(403, "invalid Host")
            return
        if self.command == "GET" and self.path == "/":
            self.response(200, self.server.page, "text/html; charset=utf-8")
            return
        if self.command == "GET" and self.path == "/aec-viewer":
            self.response(200, self.server.viewer, "text/html; charset=utf-8")
            return
        if self.command == "GET" and self.path in ("/aec-record", "/aec-record-live"):
            self.response(200, self.server.recorder, "text/html; charset=utf-8")
            return
        if not secrets.compare_digest(self.headers.get("X-Client-Token", ""), self.server.token):
            self.error_json(403, "invalid client token")
            return
        if self.command == "GET" and self.path == "/api/config":
            self.response(200, json.dumps({"device": self.server.device.geturl()}).encode())
            return
        path = self.path[4:]
        if not self.path.startswith("/api/") or not JOB_PATH.fullmatch(path):
            self.error_json(404, "unknown endpoint")
            return
        if "/chunks/" in path and self.command != "GET":
            self.error_json(405, "chunks are read-only")
            return
        if self.command not in ("GET", "POST", "PUT", "DELETE"):
            self.error_json(405, "method not allowed")
            return
        data = None
        headers = {}
        if self.command in ("POST", "PUT"):
            lengths = self.headers.get_all("Content-Length", [])
            if self.headers.get("Transfer-Encoding") or len(lengths) != 1 or not lengths[0].isdigit():
                self.error_json(400, "one Content-Length is required")
                return
            length = int(lengths[0])
            limit = MAX_UPLOAD if self.command == "PUT" else MAX_JSON
            if length > limit:
                self.error_json(413, "request body too large")
                return
            data = self.rfile.read(length)
            if len(data) != length:
                self.error_json(400, "incomplete request body")
                return
            headers["Content-Type"] = self.headers.get("Content-Type", "")
        connection = http.client.HTTPConnection(self.server.device.hostname, self.server.device.port, timeout=15)
        try:
            connection.request(self.command, path, body=data, headers=headers)
            upstream = connection.getresponse()
        except (OSError, http.client.HTTPException) as error:
            connection.close()
            self.error_json(502, "device service unavailable: " + str(error))
            return
        try:
            self.send_response(upstream.status)
            self.send_header("Content-Type", upstream.getheader("Content-Type", "application/octet-stream"))
            length = upstream.getheader("Content-Length")
            if length is not None:
                self.send_header("Content-Length", length)
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.end_headers()
            while True:
                chunk = upstream.read(65536)
                if not chunk:
                    break
                self.wfile.write(chunk)
        except (OSError, http.client.HTTPException) as error:
            self.log_error("response interrupted: %s", error)
            self.close_connection = True
        finally:
            connection.close()

    do_GET = dispatch
    do_POST = dispatch
    do_PUT = dispatch
    do_DELETE = dispatch


def main():
    parser = argparse.ArgumentParser(description="Local web client for gm86x HTTP service")
    parser.add_argument("--device", required=True, help="device service URL, e.g. http://192.168.120.121:8080")
    parser.add_argument("--port", type=int, default=8765, help="local browser port (default: 8765)")
    args = parser.parse_args()
    device = urlsplit(args.device)
    try:
        valid = (device.scheme == "http" and device.hostname and device.port
                 and not device.username and not device.password
                 and device.path in ("", "/") and not device.query and not device.fragment)
    except ValueError:
        valid = False
    if not valid:
        parser.error("--device must be an HTTP URL with host and port, without a path")
    if not 0 <= args.port <= 65535:
        parser.error("--port must be between 0 and 65535")
    server = ClientServer(args.port, device)
    print(f"Device: {device.geturl()}\nOpen: http://127.0.0.1:{server.server_port}/", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
