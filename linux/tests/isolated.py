"""Run the test-only browser on its own display, session bus and empty user dirs."""

import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile


def run(dbus, xvfb, browser):
    root = tempfile.mkdtemp(prefix="dynamic-browser-")
    try:
        env = {
            "PATH": os.environ["PATH"],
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
        proc = subprocess.Popen(
            [dbus, "--", xvfb, "-a", "-s", "-screen 0 1280x800x24 -nolisten tcp",
             browser, "--self-test"],
            env=env, cwd=root, start_new_session=True,
        )
        try:
            return proc.wait(timeout=60)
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
    sys.exit(run(*sys.argv[1:]))
