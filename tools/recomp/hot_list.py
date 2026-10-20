#!/usr/bin/env python3
"""The hot translated functions of Razor PC-sample captures, for recomp.py --hot-list (spec M18-D6's function ordering).

usage: hot_list.py --share <0..1> --out <file> <report.json> [<report.json> ...]

Each report.json is the analysis of one Razor CPU capture (its "functions": a name and a sample count each). The
samples of every translated function (game::recomp::generated::f_XXXXXXXX) are summed across the captures, and the
hottest are kept until they hold `share` of all the translated samples. The file lists one address a line, hottest
first, with its samples as a comment. It comes from runs of the user's game, so keep it outside the repository.
"""
import json
import re
import sys
from pathlib import Path

TRANSLATED = re.compile(r"generated::f_([0-9A-F]{8})\(")


def hottest(reports, share):
    samples = {}
    for report in reports:
        for function in report["functions"]:
            match = TRANSLATED.search(function["name"])
            if match:
                address = int(match.group(1), 16)
                samples[address] = samples.get(address, 0) + int(function["samples"])
    ranked = sorted(samples.items(), key=lambda item: (-item[1], item[0]))
    total = sum(samples.values())
    kept, held = [], 0
    for address, count in ranked:
        if total and held >= share * total:
            break
        kept.append((address, count))
        held += count
    return kept


def main(argv):
    args = list(argv)
    share = out = None
    reports = []
    try:
        while args:
            flag = args.pop(0)
            if flag == "--share":
                share = float(args.pop(0))
            elif flag == "--out":
                out = args.pop(0)
            else:
                reports.append(flag)
        if share is None or out is None or not reports or not 0 < share <= 1:
            raise ValueError("needs --share in (0, 1], --out and at least one report.json")
    except (IndexError, ValueError) as error:
        print(f"hot_list.py: {error}", file=sys.stderr)
        return 2
    kept = hottest([json.loads(Path(r).read_text(encoding="utf-8")) for r in reports], share)
    lines = [f"# hot translated functions ({len(kept)}), from: " + ", ".join(reports)]
    lines += [f"{address:08X}  # {count} samples" for address, count in kept]
    Path(out).write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"hot_list: {len(kept)} functions -> {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
