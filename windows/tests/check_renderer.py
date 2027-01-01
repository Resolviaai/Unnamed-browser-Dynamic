"""Check the WebView2 renderer measurement with disposable single-frame pages."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def run(exe, folder, private):
    src = folder / "sample.html"
    src.write_text("<title>Isolated sample</title><h1>Ready</h1>", encoding="utf8")
    out = folder / ("private.json" if private else "normal.json")
    args = [exe, "--bench", src.as_uri(), str(out), "--hold-ms", "1000"]
    if private:
        args.append("--private")
    subprocess.run(args, check=True, timeout=40)
    result = json.loads(out.read_text(encoding="utf8"))
    assert result["privateVerified"] and result["actualPrivate"] == private
    assert result["passwordAutosave"] is False
    size = result["singleFrameRendererBytes"]
    total = result["memory"]["privateBytes"]
    print("private", private, "renderer bytes", size, "total bytes", total)
    assert 0 < size < total, "Expected one measurable top-level renderer"


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as temp:
        for mode in (False, True):
            run(sys.argv[1], Path(temp), mode)
