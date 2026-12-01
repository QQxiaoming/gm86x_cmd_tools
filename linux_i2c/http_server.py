import base64
import http.server
import json
import os
import queue
import re
import shutil
import socket
import stat
import struct
import sys
import tempfile
import threading
import uuid

MAX_BODY = 16 * 1024 * 1024
MAX_JSON = 65536
MAX_JOBS = 100
MAX_CHUNK = 65536
NAME = re.compile(r"[A-Za-z0-9_][A-Za-z0-9_.-]{0,127}\Z")
RESERVED = {"__stdout", "__stderr"}
root = tempfile.mkdtemp(prefix="gm86x-http-")
jobs = {}
lock = threading.Lock()
pending = queue.Queue()
worker_error = None


def recv_exact(sock, length):
    data = bytearray()
    while len(data) < length:
        part = sock.recv(length - len(data))
        if not part:
            raise RuntimeError("device worker disconnected")
        data.extend(part)
    return data


def send_job(sock, job):
    values = [job["directory"], job["command"], *job["args"]]
    request = bytearray(struct.pack("!I", len(values)))
    for value in values:
        data = value.encode("utf-8")
        request.extend(struct.pack("!I", len(data)))
        request.extend(data)
    sock.sendall(request)
    status, length = struct.unpack("!II", recv_exact(sock, 8))
    if length > MAX_JSON:
        raise RuntimeError("invalid device worker response length")
    message = recv_exact(sock, length).decode("utf-8", "replace")
    if status not in (0, 1, 2):
        raise RuntimeError("invalid device worker status")
    return status, message


def set_control(job, value):
    path = job["directory"] + ".control"
    temporary = path + ".tmp"
    with open(temporary, "w", encoding="ascii") as stream:
        stream.write(value + "\n")
    os.replace(temporary, path)


def acknowledged_control(job):
    try:
        with open(job["directory"] + ".ack", encoding="ascii") as stream:
            value = stream.read().strip()
    except FileNotFoundError:
        return None
    if value not in ("run", "pause", "stop"):
        raise RuntimeError("invalid AEC control acknowledgement")
    return value


def worker_loop(sock):
    global worker_error
    while True:
        job = pending.get()
        with lock:
            job["state"] = "running"
        try:
            status, message = send_job(sock, job)
        except (OSError, RuntimeError) as error:
            with lock:
                worker_error = str(error)
                job["state"] = "failed"
                job["error"] = worker_error
                while True:
                    try:
                        queued = pending.get_nowait()
                    except queue.Empty:
                        break
                    queued["state"] = "failed"
                    queued["error"] = worker_error
            print("Device worker failed:", error, file=sys.stderr, flush=True)
            return
        with lock:
            job["state"] = ("succeeded", "failed", "stopped")[status]
            job["error"] = message


def safe_name(name):
    return bool(NAME.fullmatch(name)) and name not in (".", "..")


def open_regular(path):
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW)
    info = os.fstat(fd)
    if not stat.S_ISREG(info.st_mode):
        os.close(fd)
        raise ValueError("not a regular file")
    return os.fdopen(fd, "rb"), info.st_size


def tail(path):
    try:
        stream, size = open_regular(path)
        with stream:
            stream.seek(max(0, size - 8192))
            return stream.read(8192).decode("utf-8", "replace")
    except FileNotFoundError:
        return ""


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def setup(self):
        super().setup()
        self.connection.settimeout(10)
        self.response_started = False

    def send_response(self, code, message=None):
        self.response_started = True
        super().send_response(code, message)

    def reply(self, status, body):
        data = json.dumps(body, ensure_ascii=True).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def body(self, maximum, content_type):
        if self.headers.get("Transfer-Encoding"):
            raise ValueError("transfer encoding is not supported")
        lengths = self.headers.get_all("Content-Length", [])
        if len(lengths) != 1 or not lengths[0].isdigit():
            raise ValueError("one Content-Length is required")
        if self.headers.get_content_type() != content_type:
            raise ValueError("expected Content-Type: " + content_type)
        length = int(lengths[0])
        if length > maximum:
            raise ValueError("request body too large")
        data = self.rfile.read(length)
        if len(data) != length:
            raise ValueError("incomplete request body")
        return data

    def route(self):
        parts = self.path.split("/")
        if len(parts) < 3 or parts[1] != "jobs" or not re.fullmatch(r"[0-9a-f]{32}", parts[2]):
            return None, parts
        with lock:
            return jobs.get(parts[2]), parts

    def handle_errors(self, method):
        try:
            method()
        except (ValueError, UnicodeError, json.JSONDecodeError) as error:
            self.reply(400, {"error": str(error)})
        except (BrokenPipeError, ConnectionResetError, TimeoutError) as error:
            print("HTTP client disconnected:", error, file=sys.stderr, flush=True)
        except (OSError, RuntimeError) as error:
            print("HTTP request error:", error, file=sys.stderr, flush=True)
            if not self.response_started:
                self.reply(500, {"error": str(error)})
            else:
                self.close_connection = True

    def do_POST(self):
        self.handle_errors(self.post)

    def post(self):
        if self.path == "/jobs":
            body = json.loads(self.body(MAX_JSON, "application/json"))
            if body != {}:
                raise ValueError("job creation requires an empty JSON object")
            with lock:
                if len(jobs) >= MAX_JOBS:
                    self.reply(429, {"error": "job limit reached; delete finished jobs"})
                    return
                job_id = uuid.uuid4().hex
                directory = os.path.join(root, job_id)
                os.mkdir(directory, 0o700)
                jobs[job_id] = {"id": job_id, "directory": directory, "state": "pending", "error": ""}
            self.reply(201, {"id": job_id, "state": "pending"})
            return
        job, parts = self.route()
        if job and len(parts) == 4 and parts[3] == "control":
            body = json.loads(self.body(MAX_JSON, "application/json"))
            if not isinstance(body, dict) or set(body) != {"action"} or body["action"] not in ("pause", "resume", "stop"):
                raise ValueError("expected action pause, resume or stop")
            with lock:
                if job["state"] != "running" or job.get("command") != "de100-record-aec":
                    self.reply(409, {"error": "only a running AEC recording can be controlled"})
                    return
                if job["control"] == "stop":
                    self.reply(409, {"error": "stop already requested"})
                    return
                requested = {"pause": "pause", "resume": "run", "stop": "stop"}[body["action"]]
                set_control(job, requested)
                job["control"] = requested
            self.reply(202, {"id": job["id"], "control": requested})
            return
        if not job or len(parts) != 4 or parts[3] != "run":
            self.reply(404, {"error": "unknown endpoint or job"})
            return
        body = json.loads(self.body(MAX_JSON, "application/json"))
        if not isinstance(body, dict) or set(body) != {"command", "args"}:
            raise ValueError("expected command and args")
        command, args = body["command"], body["args"]
        if not isinstance(command, str) or not command or not isinstance(args, list) or len(args) > 128:
            raise ValueError("invalid command or args")
        if any(not isinstance(value, str) or "\0" in value or len(value.encode("utf-8")) > 65536
               for value in [command, *args]):
            raise ValueError("arguments must be strings without NUL")
        with lock:
            if job["state"] != "pending":
                self.reply(409, {"error": "job already started"})
                return
            if worker_error:
                self.reply(503, {"error": "device worker unavailable: " + worker_error})
                return
            if command == "de100-record-aec":
                set_control(job, "run")
                job["control"] = "run"
            job.update(command=command, args=args, state="queued")
            pending.put(job)
        self.reply(202, {"id": job["id"], "state": "queued"})

    def do_PUT(self):
        self.handle_errors(self.put)

    def put(self):
        job, parts = self.route()
        if not job or len(parts) != 5 or parts[3] != "files" or not safe_name(parts[4]) or parts[4] in RESERVED:
            self.reply(404, {"error": "unknown endpoint, job or invalid file name"})
            return
        data = self.body(MAX_BODY, "application/octet-stream")
        with lock:
            if job["state"] != "pending":
                self.reply(409, {"error": "uploads are allowed only before the job starts"})
                return
            path = os.path.join(job["directory"], parts[4])
            try:
                fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600)
            except FileExistsError:
                self.reply(409, {"error": "file already exists"})
                return
            with os.fdopen(fd, "wb") as stream:
                stream.write(data)
        self.reply(201, {"name": parts[4], "size": len(data)})

    def do_GET(self):
        self.handle_errors(self.get)

    def get(self):
        job, parts = self.route()
        if not job:
            self.reply(404, {"error": "unknown endpoint or job"})
            return
        if (len(parts) == 7 and parts[3] == "files" and safe_name(parts[4])
                and parts[5] == "chunks"):
            if not re.fullmatch(r"[0-9]{1,16}", parts[6]):
                raise ValueError("invalid file offset")
            offset = int(parts[6])
            if offset > 9007199254740991:
                raise ValueError("file offset exceeds supported range")
            try:
                stream, size = open_regular(os.path.join(job["directory"], parts[4]))
            except FileNotFoundError:
                self.reply(404, {"error": "file not found"})
                return
            with stream:
                if offset > size:
                    self.reply(416, {"error": "file offset exceeds current size"})
                    return
                stream.seek(offset)
                expected = min(MAX_CHUNK, size - offset)
                data = stream.read(expected)
                if len(data) != expected:
                    raise RuntimeError("file changed while reading chunk")
            self.reply(200, {"offset": offset, "next_offset": offset + len(data),
                             "size": size, "data": base64.b64encode(data).decode("ascii")})
            return
        if len(parts) == 3:
            with lock:
                result = {key: job[key] for key in ("id", "state", "error")}
                if job.get("command") == "de100-record-aec":
                    result["control"] = job["control"]
                    result["control_ack"] = acknowledged_control(job)
            result["stdout_tail"] = tail(os.path.join(job["directory"], "__stdout"))
            result["stderr_tail"] = tail(os.path.join(job["directory"], "__stderr"))
            self.reply(200, result)
            return
        if len(parts) == 4 and parts[3] == "files":
            files = []
            for name in sorted(os.listdir(job["directory"])):
                if not safe_name(name):
                    continue
                try:
                    stream, size = open_regular(os.path.join(job["directory"], name))
                    stream.close()
                    files.append({"name": name, "size": size})
                except FileNotFoundError:
                    continue
                except ValueError:
                    continue
            self.reply(200, {"files": files})
            return
        if len(parts) == 5 and parts[3] == "files" and safe_name(parts[4]):
            try:
                stream, size = open_regular(os.path.join(job["directory"], parts[4]))
            except FileNotFoundError:
                self.reply(404, {"error": "file not found"})
                return
            with stream:
                self.send_response(200)
                self.send_header("Content-Type", "application/octet-stream")
                self.send_header("Content-Length", str(size))
                self.end_headers()
                remaining = size
                while remaining:
                    data = stream.read(min(65536, remaining))
                    if not data:
                        raise RuntimeError("file changed while downloading")
                    self.wfile.write(data)
                    remaining -= len(data)
            return
        self.reply(404, {"error": "unknown endpoint"})

    def do_DELETE(self):
        self.handle_errors(self.delete)

    def delete(self):
        job, parts = self.route()
        if not job or len(parts) != 3:
            self.reply(404, {"error": "unknown endpoint or job"})
            return
        with lock:
            if job["state"] in ("queued", "running"):
                self.reply(409, {"error": "cannot delete a running or queued job"})
                return
            shutil.rmtree(job["directory"])
            for suffix in (".control", ".ack", ".ack.tmp"):
                try:
                    os.unlink(job["directory"] + suffix)
                except FileNotFoundError:
                    pass
            del jobs[job["id"]]
        self.reply(200, {"deleted": job["id"]})


def main():
    listener_fd, worker_fd = map(int, sys.argv[1:3])
    worker = socket.socket(fileno=worker_fd)
    threading.Thread(target=worker_loop, args=(worker,), daemon=True).start()
    server = http.server.HTTPServer(("127.0.0.1", 0), Handler, bind_and_activate=False)
    server.socket.close()
    server.socket = socket.socket(fileno=listener_fd)
    server.server_address = server.socket.getsockname()
    print("WARNING: unauthenticated HTTP allows all commands and server file access; use only on a trusted network.",
          file=sys.stderr, flush=True)
    print("HTTP listening on %s:%d; job files: %s" % (*server.server_address, root),
          file=sys.stderr, flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("HTTP service interrupted; running commands may be incomplete", file=sys.stderr, flush=True)
    finally:
        server.server_close()
        worker.close()


if __name__ == "__main__":
    main()
