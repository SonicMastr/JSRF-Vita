"""The per-thread census of a Razor PC-sample capture (spec M22-D1).

Razor's HitCount table is the whole process's PC samples by address: no thread, no call stack. Two things in the same
database do carry the thread, and this script uses both:

  * ThreadBar and SyscallBar: each thread's scheduled time, and the time it spends in each system call, so the kernel
    and the Vita's modules (SceLibKernel, SceGxm) can be bounded per thread even though their samples cannot be split;
  * the symbols themselves: a function belongs to one thread by where it is defined and who calls it. thread_rules.csv
    is that table (first matching regular expression wins), written against the sources.

A sample's weight in milliseconds is the capture's sample count over the process's scheduled thread time, the same for
every thread (Razor samples each core at a fixed period), so a symbol's milliseconds a frame are its samples divided by
that density and by the frames in the capture.

Usage: python thread_census.py <capture dir> <nm -C -S output> [--rules thread_rules.csv] [--top N] [--module-top N]
The capture dir holds cpu.db and capture.json (razor_cpu_capture.ps1); the symbol file is
`arm-vita-eabi-nm -C -S --defined-only <jsrf-native ELF>` of the SELF that was captured. Reads only; prints Markdown.
"""
import argparse
import bisect
import csv
import json
import re
import sqlite3
from collections import Counter, defaultdict
from contextlib import closing
from pathlib import Path

TEXT_LOAD = 0x81000000   # where the ELF's text segment is linked; capture.json's first segment is where it ran


def qualified(name):
    """The qualified function name of a demangled symbol, without its return type, arguments or clone suffix."""
    depth = 0
    cut = len(name)
    for i, ch in enumerate(name):
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
        elif ch == "(" and depth == 0 and not name.startswith("(anonymous", i):
            cut = i
            break
    head = name[:cut]
    depth = 0
    start = 0
    for i, ch in enumerate(head):
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
        elif ch == " " and depth == 0 and not head[max(0, i - 10):i].endswith("(anonymous"):
            start = i + 1
    return head[start:].strip()


def load_rules(path):
    rows = []
    with open(path, newline="", encoding="utf-8") as handle:
        lines = (line for line in handle if not line.startswith("#"))
        for row in csv.DictReader(lines):
            rows.append((re.compile(row["pattern"]), row["owner"]))
    return rows


def owner_of(name, rules):
    """The owner of one demangled symbol. `name` may carry a return type and arguments (write_indices does)."""
    short = qualified(name)
    for pattern, owner in rules:
        if pattern.search(short) or pattern.search(name):
            return owner
    return "unknown"


def load_symbols(path, offset):
    symbols = []
    with open(path, encoding="utf-8", errors="replace") as handle:
        for line in handle:
            parts = line.rstrip("\n").split(" ", 3)
            if len(parts) == 4 and parts[3]:
                symbols.append((int(parts[0], 16) + offset, int(parts[1], 16), parts[3]))
    symbols.sort()
    return symbols


def module_ranges(metadata):
    ranges = []
    for module in metadata.get("runtime_modules", []):
        for segment in module["segments"]:
            ranges.append((segment["base"], segment["base"] + segment["size"], module["name"]))
    ranges.sort()
    return ranges


def frame_count(db, length):
    """Frames in the capture: its length over the mean length of the first frame type's frames."""
    row = db.execute("SELECT AVG(Stop - Start) FROM Frame WHERE FrameTypeId = 0 AND Stop > Start").fetchone()
    if not row or not row[0]:
        return None
    return length / row[0]


def census(capture_dir, symbols_path, rules, frames=None):
    capture_dir = Path(capture_dir)
    with open(capture_dir / "capture.json", encoding="utf-8-sig") as handle:
        metadata = json.load(handle)
    offset = metadata["runtime_module"]["segments"][0]["base"] - TEXT_LOAD
    symbols = load_symbols(symbols_path, offset)
    starts = [s[0] for s in symbols]
    modules = module_ranges(metadata)
    module_starts = [m[0] for m in modules]
    with closing(sqlite3.connect("file:%s?mode=ro" % (capture_dir / "cpu.db").as_posix(), uri=True)) as db:
        length, pid, rate = db.execute("SELECT CaptureLength, GameProcessId, ClockRate FROM CpuCapture").fetchone()
        frames = frames or frame_count(db, length) or 1.0
        threads = {r[0]: (r[1], r[2], r[3].strip()) for r in
                   db.execute("SELECT ProcessThreadId, ProcessId, ThreadId, ThreadName FROM Thread")}
        scheduled = Counter()
        for key, core, start, stop in db.execute("SELECT ProcessThreadId, CpuCoreId, Start, Stop FROM ThreadBar"):
            if key in threads and threads[key][0] == pid and core <= 2:
                lo, hi = max(0, start), min(length, stop)
                if hi > lo:
                    scheduled[key] += hi - lo
        syscall_names = {r[0]: r[1] for r in db.execute("SELECT SyscallId, SyscallName FROM Syscall")}
        syscalls = defaultdict(Counter)
        syscall_counts = Counter()
        for start, stop, key, sid in db.execute("SELECT Start, Stop, ProcessThreadId, SyscallId FROM SyscallBar"):
            if key in threads and threads[key][0] == pid:
                syscalls[key][syscall_names.get(sid, str(sid))] += max(0, min(length, stop) - max(0, start))
                syscall_counts[key] += 1
        hits = Counter()
        module_hits = defaultdict(Counter)
        total = 0
        for address, count in db.execute("SELECT Address, HitCount FROM HitCount"):
            total += count
            i = bisect.bisect_right(starts, address) - 1
            if i >= 0 and address < symbols[i][0] + max(2, symbols[i][1]):
                hits[symbols[i][2]] += count
                continue
            if address < 0x40000000:
                name = "<kernel>"
            else:
                j = bisect.bisect_right(module_starts, address) - 1
                name = "<%s>" % modules[j][2] if j >= 0 and address < modules[j][1] else "<unresolved>"
            hits[name] += count
            module_hits[name][address] += count
    process_ms = 1000.0 * sum(scheduled.values()) / rate
    samples_per_ms = total / process_ms if process_ms else 1.0

    def per_frame(samples):
        return samples / samples_per_ms / frames   # milliseconds of one thread's time a frame

    owners = Counter()
    by_thread = Counter()
    rows = []
    for name, count in hits.items():
        owner = owner_of(name, rules)
        owners[owner] += count
        by_thread[owner.split("/")[0]] += count
        rows.append((count, owner, name))
    rows.sort(reverse=True)
    return {
        "capture_ms": 1000.0 * length / rate, "frames": frames, "samples": total, "samples_per_ms": samples_per_ms,
        "threads": [{"name": threads[k][2], "id": threads[k][1], "scheduled_ms": 1000.0 * v / rate,
                     "ms_per_frame": 1000.0 * v / rate / frames,
                     "syscalls": syscall_counts[k],
                     "syscall_ms_per_frame": 1000.0 * sum(syscalls[k].values()) / rate / frames,
                     "top_syscalls": [[n, 1000.0 * t / rate / frames] for n, t in syscalls[k].most_common(4)]}
                    for k, v in sorted(scheduled.items(), key=lambda kv: -kv[1])],
        "owners": {o: per_frame(c) for o, c in owners.most_common()},
        "thread_owners": {o: per_frame(c) for o, c in by_thread.most_common()},
        "rows": [{"ms_per_frame": per_frame(c), "owner": o, "name": n} for c, o, n in rows],
        "modules": {m: [[a, per_frame(c)] for a, c in cnt.most_common(12)] for m, cnt in module_hits.items()},
        "module_totals": {m: per_frame(sum(cnt.values())) for m, cnt in module_hits.items()},
    }


def markdown(result, top, module_top):
    out = ["Capture %.0f ms, %.1f frames, %d samples (%.0f a millisecond of thread time)."
           % (result["capture_ms"], result["frames"], result["samples"], result["samples_per_ms"]), "",
           "| Thread | Scheduled ms a frame | System calls | In system calls, ms a frame | Longest calls |",
           "|---|---:|---:|---:|---|"]
    for t in result["threads"][:12]:
        out.append("| %s (%s) | %.2f | %d | %.2f | %s |" % (
            t["name"], t["id"], t["ms_per_frame"], t["syscalls"], t["syscall_ms_per_frame"],
            ", ".join("%s %.2f" % (n, ms) for n, ms in t["top_syscalls"])))
    out += ["", "Samples by owner (ms of that thread's time a frame; `translated` is the game thread and CRI's "
            "guest threads together, `system` every thread):", "", "| Owner | ms a frame |", "|---|---:|"]
    out += ["| %s | %.2f |" % (o, ms) for o, ms in result["owners"].items()]
    out += ["", "By thread: " + ", ".join("%s %.2f" % (o, ms) for o, ms in result["thread_owners"].items())]
    out += ["", "Top symbols:", "", "| ms a frame | Owner | Symbol |", "|---:|---|---|"]
    for r in result["rows"][:top]:
        out.append("| %.3f | %s | `%s` |" % (r["ms_per_frame"], r["owner"], r["name"][:110]))
    ranked = sorted(result["modules"].items(), key=lambda kv: -result["module_totals"][kv[0]])[:4]
    for module, entries in ranked:
        out += ["", "%s by address (%.2f ms a frame in all threads):" % (module, result["module_totals"][module]), ""]
        out += ["- 0x%08x: %.3f ms" % (a, ms) for a, ms in entries[:module_top]]
    return "\n".join(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("capture_dir")
    parser.add_argument("symbols")
    parser.add_argument("--rules", default=str(Path(__file__).with_name("thread_rules.csv")))
    parser.add_argument("--top", type=int, default=60)
    parser.add_argument("--module-top", type=int, default=8)
    parser.add_argument("--frames", type=float, default=None,
                        help="frames in the capture (default: from the Frame table)")
    args = parser.parse_args()
    print(markdown(census(args.capture_dir, args.symbols, load_rules(args.rules), args.frames), args.top,
                   args.module_top))


if __name__ == "__main__":
    main()
