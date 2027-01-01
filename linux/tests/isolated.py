"""Run the test-only browser on its own display, session bus and empty user dirs."""

from http.server import BaseHTTPRequestHandler, HTTPServer
import threading
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile


class Fixture(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path not in ("/first", "/second"):
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(b"<!doctype html><title>Offline fixture</title><p>Loaded</p>")

    def log_message(self, *args):
        pass


def report_memory(proc):
    # Sample only the subprocess group owned by this test. PSS apportions
    # shared libraries among the processes using them instead of double counting.
    for line in proc.stdout:
        if line.strip() not in ("live", "sleeping"):
            continue
        rows = subprocess.check_output(["ps", "--cols", "160", "-eo", "pgid=,comm=,pss="], text=True)
        group = [row.split() for row in rows.splitlines() if row.split()[0] == str(proc.pid)]
        kib = sum(int(row[-1]) for row in group if row[-1].isdigit())
        renderers = sum(row[1].startswith("WebKitWeb") for row in group)
        print(f"{line.strip()}: {kib / 1024:.1f} MiB group PSS, {renderers} WebKit renderers", flush=True)


def run(dbus, xvfb, browser, port):
    root = tempfile.mkdtemp(prefix="dynamic-browser-")
    try:
        env = {
            "PATH": os.environ["PATH"],
            "SAPPION_TEST_ORIGIN": f"http://127.0.0.1:{port}",
            "LANG": "C.UTF-8",
            "GDK_BACKEND": "x11",
            "GTK_A11Y": "none",
            "MESA_SHADER_CACHE_DISABLE": "1",
        }
        for key in ("HOME", "TMPDIR", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME",
                    "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"):
            path = Path(root, key)
            path.mkdir(mode=0o700)
            env[key] = str(path)
        sample = os.environ.get("SAPPION_MEMORY_SAMPLE") == "1"
        if sample:
            env["SAPPION_MEMORY_SAMPLE"] = "1"
        proc = subprocess.Popen(
            [dbus, "--", xvfb, "-a", "-s", "-screen 0 1280x800x24 -nolisten tcp",
             browser, "--self-test"],
            env=env, cwd=root, start_new_session=True,
            stdout=subprocess.PIPE if sample else None, text=True,
        )
        try:
            if sample:
                sampler = threading.Thread(target=report_memory, args=(proc,), daemon=True)
                sampler.start()
            status = proc.wait(timeout=60)
            if sample:
                sampler.join(timeout=2)
            return status
        finally:
            try:
                os.killpg(proc.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
    finally:
        shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    with HTTPServer(("127.0.0.1", 0), Fixture) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            sys.exit(run(*sys.argv[1:], server.server_port))
        finally:
            server.shutdown()
