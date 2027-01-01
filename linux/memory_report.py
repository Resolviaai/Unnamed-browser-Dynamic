"""Read-only Linux memory report for a single SAPPION process tree.

Use the same desktop account as the browser. No command lines, URLs, or
environment variables are read. Results use KiB internally and MiB for display.
"""
import argparse
from collections import defaultdict
from pathlib import Path
import sys


def process_table(proc=Path("/proc")):
    table = {}
    for path in proc.glob("[0-9]*"):
        try:
            stat = (path / "stat").read_bytes()
            # comm can contain spaces or ')'. The remaining fields start at state.
            end = stat.rindex(b")")
            name = stat[stat.index(b"(") + 1:end].decode(errors="replace")
            fields = stat[end+1:].split()
            if fields[0] != b"Z":
                table[int(path.name)] = (name, int(fields[1]), int(fields[2]), fields[19])
        except (OSError, ValueError, IndexError):
            continue  # Vanished, hidden or inaccessible.
    return table


def roots(table, name="dynamic-browser", group=None):
    return [pid for pid, (comm, _, pgid, _) in table.items()
            if comm == name and (group is None or pgid == group)]


def descendants(table, root):
    children = defaultdict(list)
    for pid, (_, parent, _, _) in table.items():
        children[parent].append(pid)
    pending = [root]
    seen = set()
    while pending:
        pid = pending.pop()
        if pid not in table or pid in seen:
            continue
        seen.add(pid)
        yield pid
        pending.extend(children[pid])


def sample(table, root, proc=Path("/proc")):
    rows = []
    for pid in descendants(table, root):
        name, _, _, start = table[pid]
        path = proc / str(pid)
        try:
            memory = {}
            for line in (path / "smaps_rollup").read_bytes().splitlines():
                if line.startswith((b"Pss:", b"Rss:")):
                    key, value, _ = line.split()
                    memory[key] = int(value)
            if (path / "stat").read_bytes().rsplit(b")", 1)[1].split()[19] != start:
                raise ValueError("PID reused")
            rows.append((pid, name, memory[b"Pss:"], memory[b"Rss:"]))
        except (OSError, KeyError, IndexError, ValueError):
            rows.append((pid, name, None, None))
    return rows


def report(rows, label=None):
    if not rows:
        print("Browser process unavailable.", file=sys.stderr)
        return False
    if not label:
        print(f"{'PID':>8}  {'Process':<18} {'PSS MiB':>10} {'RSS MiB':>10}")
        for pid, name, pss, rss in rows:
            values = "unavailable" if pss is None else f"{pss/1024:10.1f} {rss/1024:10.1f}"
            print(f"{pid:8}  {ascii(name)[1:-1]:<18} {values}")
    missing = sum(pss is None for _, _, pss, _ in rows)
    total = sum(pss for _, _, pss, _ in rows if pss is not None)
    renderers = sum(name.startswith("WebKitWeb") for _, name, _, _ in rows)
    partial = f" (partial, {missing} unavailable)" if missing else ""
    print(f"{label or 'SAPPION'}: {total/1024:.1f} MiB browser tree PSS, "
          f"{renderers} WebKit renderers{partial}", flush=True)
    return not missing


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, help="Choose a running dynamic-browser PID")
    args = parser.parse_args()
    table = process_table()
    browsers = roots(table)
    if args.pid is None and len(browsers) == 1:
        args.pid = browsers[0]
    if args.pid not in browsers:
        parser.error("Choose --pid from running dynamic-browser processes: " +
                     (", ".join(map(str, browsers)) or "none found"))
    return 0 if report(sample(table, args.pid)) else 1


if __name__ == "__main__":
    sys.exit(main())
