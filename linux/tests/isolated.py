"""Run the test-only browser on its own display, session bus and empty user dirs."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile


def run(dbus, xvfb, browser):
    with tempfile.TemporaryDirectory(prefix="dynamic-browser-") as root:
        env = {"PATH": os.environ["PATH"], "LANG": "C.UTF-8", "GDK_BACKEND": "x11", "GTK_A11Y": "none"}
        for key in ("HOME", "TMPDIR", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME",
                    "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"):
            path = Path(root, key)
            path.mkdir(mode=0o700)
            env[key] = str(path)
        result = subprocess.run(
            [dbus, "--", xvfb, "-a", "-s", "-screen 0 1280x800x24 -nolisten tcp",
             browser, "--self-test"],
            env=env, cwd=root, check=False,
        )
        return result.returncode


if __name__ == "__main__":
    sys.exit(run(*sys.argv[1:]))
