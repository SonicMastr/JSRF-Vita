#!/usr/bin/env python3
"""Names the first differing dword of two --dump-frame folders (spec M4b section 4.3, M4b-D11).

usage: lockstep_diff.py <dump folder A> <dump folder B>

Each folder holds <region>.bin and map.txt, as `jsrf.exe --dump-frame <n> --dump-dir <folder>` writes them; map.txt
lists each region's runs of guest memory in the order its .bin file holds them:
    <region> 0x<offset in the .bin> 0x<guest address> 0x<size>
It may also hold `stack <thread id> 0x<low> 0x<high>` lines (the guest thread stacks of that run, spec M4b-D12). They are
informational: the .bin files already have pointers into the top of any stack replaced by 0xC0000000 plus the distance
below the next 64 KB boundary, so the tool ignores them.
Prints "first difference at 0x<addr> (<region> +0x<offset>): 0x<a> vs 0x<b>" (offset within the region's .bin) and
exits 1 when the dumps differ; prints "no difference" and exits 0 when they are equal; exits 2 on a usage or file
error. Regions are compared in log order (game_globals, game_object, heap). Runs at different addresses or of different
sizes are reported as "layout differs in <region>: <runs A> vs <runs B>" (exit 1).
"""
import sys
from pathlib import Path

REGIONS = ("game_globals", "game_object", "heap")
CHUNK = 1 << 16   # equal chunks are skipped whole; only a differing chunk is searched dword by dword


def read_map(folder):
    runs = {name: [] for name in REGIONS}
    for number, line in enumerate((folder / "map.txt").read_text(encoding="utf-8").splitlines(), start=1):
        if not line or line.startswith("#"):
            continue
        fields = line.split()
        if fields[0] == "stack":
            continue
        if len(fields) != 4 or fields[0] not in runs:
            raise ValueError(f"{folder / 'map.txt'}: line {number}: expected '<region> <offset> <address> <size>'")
        runs[fields[0]].append(tuple(int(f, 16) for f in fields[1:]))
    return runs


def describe(runs):
    return ", ".join(f"0x{address:08X}+0x{size:X}" for _, address, size in runs) or "none"


def first_difference(dir_a, dir_b):
    """The report line for the first difference, or None when the dumps are equal."""
    map_a, map_b = read_map(dir_a), read_map(dir_b)
    for region in REGIONS:
        runs_a, runs_b = map_a[region], map_b[region]
        if [r[1:] for r in runs_a] != [r[1:] for r in runs_b]:
            return f"layout differs in {region}: {describe(runs_a)} vs {describe(runs_b)}"
        data_a = (dir_a / f"{region}.bin").read_bytes()
        data_b = (dir_b / f"{region}.bin").read_bytes()
        for offset, address, size in runs_a:
            for chunk in range(0, size, CHUNK):
                start, end = offset + chunk, offset + min(size, chunk + CHUNK)
                if data_a[start:end] == data_b[start:end]:
                    continue
                for at in range(start, end, 4):
                    a = int.from_bytes(data_a[at:at + 4], "little")
                    b = int.from_bytes(data_b[at:at + 4], "little")
                    if a != b:
                        return (f"first difference at 0x{address + (at - offset):08X} ({region} +0x{at:X}): "
                                f"0x{a:08X} vs 0x{b:08X}")
    return None


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    try:
        line = first_difference(Path(argv[1]), Path(argv[2]))
    except (OSError, ValueError) as e:
        print(f"lockstep_diff: {e}", file=sys.stderr)
        return 2
    print(line if line else "no difference")
    return 1 if line else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
