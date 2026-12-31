#!/usr/bin/env python3
"""S1 compatibility driver: runs SearchProto --bench <url> <out.json> per site,
collects probe JSON + PNG screenshot path. No credentials are entered or logged;
auth pages are classified from page text only."""
import argparse, json, os, subprocess, sys, time

SITES = [
    ("google-search", "https://www.google.com/"),
    ("google-signin", "https://accounts.google.com/"),
    ("youtube", "https://www.youtube.com/"),
    ("gmail", "https://mail.google.com/"),
    ("gdrive", "https://drive.google.com/"),
    ("gphotos", "https://photos.google.com/"),
    ("chatgpt", "https://chatgpt.com/"),
    ("claude", "https://claude.ai/login"),
    ("github", "https://github.com/login"),
    ("microsoft", "https://login.microsoftonline.com/"),
    ("discord", "https://discord.com/login"),
    ("linkedin", "https://www.linkedin.com/login"),
    ("example", "https://example.com/"),
]

def classify(probe):
    if not probe:
        return "NO-PROBE"
    text = (probe.get("text") or "").lower()
    title = (probe.get("title") or "").lower()
    if "couldn't sign you in" in text or "disallowed_useragent" in text or "browser isn't secure" in text or "not secure" in text and "sign" in title:
        return "AUTH-BLOCKED (embedded webview policy)"
    if "sign in" in title or "log in" in title or "login" in title:
        return "LOGIN-PAGE-REACHED"
    if probe.get("ready") == "complete":
        return "LOADED"
    return "OTHER"

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", default=os.path.join(os.path.dirname(__file__), "..", "build", "SearchProto.exe"))
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "..", "build", "compat"))
    ap.add_argument("--sites", default=",".join(n for n, _ in SITES))
    ap.add_argument("--private", action="store_true", help="run in private mode")
    ap.add_argument("--timeout", type=int, default=45)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    only = set(a.sites.split(","))
    results = []
    for name, url in SITES:
        if name not in only:
            continue
        out_json = os.path.join(a.out, name + (".private" if a.private else "") + ".json")
        cmd = [a.exe, "--bench", url, out_json] + (["--private"] if a.private else [])
        print(f"== {name} {url}", flush=True)
        t0 = time.time()
        try:
            cp = subprocess.run(cmd, capture_output=True, text=True, timeout=a.timeout + 10)
            stderr_tail = (cp.stderr or "").strip().splitlines()[-6:]
        except subprocess.TimeoutExpired:
            stderr_tail = ["TIMEOUT"]
            cp = None
        rec = {"site": name, "url": url, "wall_s": round(time.time() - t0, 1),
               "stderr_tail": stderr_tail if 'stderr_tail' in dir() else []}
        try:
            with open(out_json, encoding="utf-8") as f:
                doc = json.load(f)
            probe_raw = doc.get("probe")
            probe = json.loads(probe_raw) if isinstance(probe_raw, str) else probe_raw
            rec["exit"] = doc.get("exit"); rec["elapsedMs"] = doc.get("elapsedMs")
            if probe:
                rec["final_url"] = probe.get("href"); rec["title"] = probe.get("title")
                rec["ready"] = probe.get("ready"); rec["hasVideo"] = probe.get("hasVideo")
                rec["gl"] = probe.get("gl"); rec["ua"] = probe.get("ua")
                rec["text_head"] = (probe.get("text") or "")[:300].replace("\n", " ")
            rec["classification"] = classify(probe)
        except Exception as e:
            rec["classification"] = f"NO-RESULT ({e})"
        png = out_json[:-5] + ".png"
        rec["png"] = png if os.path.exists(png) else None
        print("  ->", rec["classification"], "|", (rec.get("title") or "")[:80], flush=True)
        results.append(rec)
    with open(os.path.join(a.out, "summary.json"), "w", encoding="utf-8") as f:
        json.dump(results, f, indent=2, ensure_ascii=False)
    print("\nWrote", os.path.join(a.out, "summary.json"))

if __name__ == "__main__":
    main()
