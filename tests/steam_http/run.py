"""Run with Python 3, OpenSSL and a C++17 compiler with libcurl development files.
Pass an already built test executable as the first argument to skip compilation.
"""
import http.server
import os
from pathlib import Path
import shutil
import ssl
import subprocess
import sys
import tempfile
import threading
import time


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/slow":
            time.sleep(0.5)
            return
        if (self.path == "/secret-path?key=secret-query&a=x%20y"
                and self.headers.get("Authorization") == "secret-header"):
            self.send_response(403)
            self.send_header("x-Test", "abc")
            self.end_headers()
            self.wfile.write(b"denied")
        else:
            self.send_response(404)
            self.end_headers()

    def do_HEAD(self):
        self.send_response(204)
        self.end_headers()

    def do_POST(self):
        assert self.headers["Content-Type"] == "application/octet-stream"
        body = self.rfile.read(int(self.headers["Content-Length"]))
        self.send_response(201)
        self.end_headers()
        self.wfile.write(body)


def compile_test(work):
    here = Path(__file__).resolve().parent
    repo = here.parents[1]
    (work / "dll").mkdir()
    (work / "dll/common_includes.h").write_text('#include "base.h"\n')
    for path in ("dll/steam_http.h", "dll/network_diagnostics.h", "dll/process_web_activity.h",
                 "dll/callsystem.h", "callsystem.cpp", "steam_http.cpp"):
        shutil.copy(repo / "dll" / path, work / path)
    shutil.copy(here / "base.h", work / "dll")
    shutil.copy(here / "test.cpp", work)
    exe = work / "test.exe"
    args = [os.getenv("CXX", "c++"), "-std=c++17", "-I", repo / "sdk/steam",
            "test.cpp", "-lcurl", "-o", exe]
    if os.name == "nt":
        args += ["-DSTEAM_WIN32", "-DNOMINMAX", "-lcrypt32", "-liphlpapi", "-lws2_32"]
    else:
        args += ["-D_LINUX", "-pthread"]
    subprocess.run(args, cwd=work, check=True)
    return exe


def run(work, exe):
    subprocess.run([os.getenv("OPENSSL", "openssl"), "req", "-x509", "-newkey", "rsa:2048",
                    "-nodes", "-days", "1", "-subj", "/CN=127.0.0.1",
                    "-addext", "subjectAltName=IP:127.0.0.1", "-keyout", "key.pem",
                    "-out", "test.pem"], cwd=work, check=True, stderr=subprocess.PIPE)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(work / "test.pem", work / "key.pem")
    local = ("127.0.0.1", 0)
    with http.server.ThreadingHTTPServer(local, Handler) as server, \
            http.server.ThreadingHTTPServer(local, Handler) as tls:
        tls.socket = ctx.wrap_socket(tls.socket, server_side=True)
        for endpoint in (server, tls):
            threading.Thread(target=endpoint.serve_forever, daemon=True).start()
        try:
            subprocess.run([exe, f"http://127.0.0.1:{server.server_port}",
                            f"https://127.0.0.1:{tls.server_port}"], cwd=work, check=True,
                           env=dict(os.environ, NO_PROXY="127.0.0.1", no_proxy="127.0.0.1"), timeout=15)
        finally:
            server.shutdown()
            tls.shutdown()
    log = (work / "123/steamhttp.log").read_text()
    assert "secret" not in log and "denied" not in log
    assert not any(field in {str(n) for n in range(908701, 908708)} for field in
                   (part.split("=")[-1] for part in log.split()))
    stages = [line.split("stage=")[1].split()[0] for line in log.splitlines() if "source=web_ticket" in line]
    assert stages == ["queued", "dispatch", "cancel", "returned", "queued", "removed",
                      "queued", "no_listener", "queued", "cleared", "queued", "manual_queue",
                      "manual_read", "cancel", "queued", "queued", "cancel", "expired"], stages
    assert "attempt=6 stage=cancel" in log and "attempt=7 stage=expired" in log
    assert "attempt=7 stage=queued result=1 has_data=0" in log
    assert "deliveries=1 cancelled=1 since_delivery_ms=" in log
    for event in ("source=network", "source=cache", "source=download-disabled",
                  "source=network-disabled", "source=cancel", "curl=60 "):
        assert event in log, event
    assert "disabled_event" not in log
    assert log.count("method=BLoggedOn ") == 2 and "prior_repeats=32" in log
    assert log.count("method=ticket_request ") == 2
    assert "role=server" in log and "role=client" in log
    assert "method=BLoggedOn result=0 origin=emulator" in log
    assert all("time_ms=" in line and "local=" in line for line in log.splitlines())
    print("Ticket callbacks, log privacy, polling, routing and certificate checks passed")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        run(work, Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else compile_test(work))
