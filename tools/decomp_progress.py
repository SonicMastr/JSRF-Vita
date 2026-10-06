#!/usr/bin/env python3
"""How much of the game's own code is decompiled (spec M9 criterion 6): the replaced functions and their bytes, against
the game functions (origin `game`) of symbols/functions.csv and symbols/discovered_functions.csv (the functions Ghidra
never defined, spec M12-D2), in total and per XBE section. Rows that replace a library function the game calls
(origin `xdk` or `crt`, such as M11's heap) count on a line of their own (spec M11-D5).

usage: decomp_progress.py [--functions <functions.csv>] [--discovered <discovered_functions.csv>] [--table <file or dir>]

The replaced functions are the addresses of the rows of game::replacements() (game/hybrid/src/replacements.cpp):
every JSRF_REPLACE, JSRF_REPLACE_FASTCALL, JSRF_REPLACE_STDCALL, JSRF_REPLACE_THISCALL and JSRF_REPLACE_METHOD row,
but not JSRF_REPLACE_PLANTED (a deliberately wrong row for the harness's own test). A function counts once however many rows
name it. Its size is functions.csv's `size` column, in bytes of code, so no disassembler is needed. Every native build
(x86-64, ARM, the Vita) needs both numbers at 100% (spec M9-D1).

Prints, for example (after M11, with the discovered functions of M12):
    decomp: 104 of 6,240 game functions (1.67%), 9,472 of 1,327,265 bytes of game code (0.71%)
      .text    63 of 6,199 functions, 5,062 of 1,322,855 bytes
      MMATRIX  41 of 41 functions, 4,410 of 4,410 bytes
      library  32 xdk/crt functions replaced, 10,364 bytes
Exits 1 when a row names an address that is neither a function nor a discovered function, and 2 on a usage error.
"""
import csv
import re
import sys
from collections import OrderedDict
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
DEFAULT_FUNCTIONS = REPO / "symbols" / "functions.csv"
DEFAULT_DISCOVERED = REPO / "symbols" / "discovered_functions.csv"
DEFAULT_TABLE = REPO / "game" / "hybrid" / "src"

# A row's macro and its first argument, the original's address. JSRF_REPLACE_PLANTED is not matched.
ROW = re.compile(r"\bJSRF_REPLACE(?:_FASTCALL|_STDCALL|_THISCALL|_METHOD)?\(\s*(0x[0-9A-Fa-f]+)")


def replaced_addresses(table_text):
    """The addresses the table's real rows replace, in table order, each once."""
    seen = OrderedDict()
    for match in ROW.finditer(table_text):
        seen[int(match.group(1), 16)] = True
    return list(seen)


def functions_by_address(functions_csv_text):
    """{address: (section, size, origin)} for every function of functions.csv."""
    out = {}
    for row in csv.DictReader(functions_csv_text.splitlines()):
        out[int(row["address"], 16)] = (row["section"], int(row["size"]), row["origin"])
    return out


def discovered_by_address(discovered_csv_text):
    """{address: (section, size, origin)} for every function of discovered_functions.csv."""
    out = {}
    for row in csv.DictReader(discovered_csv_text.splitlines()):
        out[int(row["address"], 16)] = (row["section"], int(row["size"]), row["origin"])
    return out


def table_text(table):
    """The replacement table's source: one file, or every .cpp under a directory (the per-area tables, M12-D9)."""
    if table.is_dir():
        return "\n".join(p.read_text(encoding="utf-8") for p in sorted(table.rglob("*.cpp")))
    return table.read_text(encoding="utf-8")


def report(functions, addresses):
    """The report's lines, or raises ValueError naming an address that is not a function of functions.csv."""
    unknown = [a for a in addresses if a not in functions]
    if unknown:
        raise ValueError("not a known function: " + ", ".join(f"0x{a:08X}" for a in unknown))
    sections = OrderedDict()
    for section, size, origin in functions.values():
        if origin != "game":
            continue
        totals = sections.setdefault(section, [0, 0, 0, 0])   # functions, bytes, replaced functions, replaced bytes
        totals[0] += 1
        totals[1] += size
    library_functions = library_bytes = 0
    for a in addresses:
        section, size, origin = functions[a]
        if origin != "game":
            library_functions += 1
            library_bytes += size
            continue
        sections[section][2] += 1
        sections[section][3] += size
    all_functions = sum(t[0] for t in sections.values())
    all_bytes = sum(t[1] for t in sections.values())
    done_functions = sum(t[2] for t in sections.values())
    done_bytes = sum(t[3] for t in sections.values())
    lines = [f"decomp: {done_functions:,} of {all_functions:,} game functions ({100 * done_functions / all_functions:.2f}%), "
             f"{done_bytes:,} of {all_bytes:,} bytes of game code ({100 * done_bytes / all_bytes:.2f}%)"]
    for section, (count, size, done, done_size) in sections.items():
        lines.append(f"  {section:<8} {done:,} of {count:,} functions, {done_size:,} of {size:,} bytes")
    lines.append(f"  {'library':<8} {library_functions:,} xdk/crt functions replaced, {library_bytes:,} bytes")
    return lines


def main(argv):
    args = list(argv)
    paths = {"--functions": DEFAULT_FUNCTIONS, "--discovered": DEFAULT_DISCOVERED, "--table": DEFAULT_TABLE}
    while args:
        flag = args.pop(0)
        if flag in paths and args:
            paths[flag] = Path(args.pop(0))
        else:
            print(__doc__.strip().splitlines()[2], file=sys.stderr)
            return 2
    functions = functions_by_address(paths["--functions"].read_text(encoding="utf-8"))
    if paths["--discovered"].exists():
        functions.update(discovered_by_address(paths["--discovered"].read_text(encoding="utf-8")))
    try:
        lines = report(functions, replaced_addresses(table_text(paths["--table"])))
    except ValueError as e:
        print(f"decomp_progress: {e}", file=sys.stderr)
        return 1
    print("\n".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
