#!/usr/bin/env python3
"""Which game functions can be decompiled next (spec M12-D3): the bottom-up frontier and its layers.

usage: decomp_frontier.py [--symbols <dir>] [--table <file or dir>] [--window <lo>-<hi>] [--strict] [--layers]
                          [--blockers]

A game function (origin `game` in symbols/functions.csv or symbols/discovered_functions.csv) that is not yet replaced
is closable when every function it reaches through symbols/calls.csv is portable already:
- a replaced function (a row of the override lists, game/overrides/<area>.inc, spec M14-D11);
- a CRT helper with a portable form (spec M11-D6, MAPPED_CRT below);
- an XDK function a library replaces (an xdk_row in libs/<library>/src, spec M20-D3), which decompiled code calls
  through the guest-call registry;
- the function itself (a self-call);
- a thunk (a function of at most 5 bytes whose only reference is a tail jump) to a function that is portable.

What blocks a function:
- a call or tail jump to game code not yet replaced, or to library code with no portable form;
- a call into the middle of a function;
- a call through the kernel thunk table.

Data and imm references (a function taking another's address) do not block, and neither does an exception frame
(spec M12-D7) or a virtual or indirect call, which decompiled code makes through the guest-call registry (spec M20-D2).

Prints the frontier: closable functions in address order, with their sizes. Options:
- --layers: the bottom-up layers instead, each assuming the layers before it are done;
- --window: restrict what is printed to [lo, hi); the analysis is the whole program, so a function in the window
  may need one outside it that a later layer closes;
- --strict (with --window): only functions in the window may be closed, which is what one batch of that window can
  do on its own;
- --blockers: each function in the window that is not closable, with its first blockers.

Exits 2 on a usage error.
"""
import csv
import re
import sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import decomp_progress  # noqa: E402

REPO = Path(__file__).resolve().parent.parent
DEFAULT_SYMBOLS = REPO / "symbols"
DEFAULT_TABLE = REPO / "game" / "overrides"
DEFAULT_LIBS = REPO / "libs"

# The CRT helpers decompiled game code maps to portable forms (spec M11-D6; AGENTS "Decompiling game code"), by the
# addresses of their original entries (CRT survey, docs/superpowers/notes/2026-10-06-m11-crt-survey.md). The malloc
# family is not listed: its functions are replaced rows.
MAPPED_CRT = {
    0x0017C3E8: "_ftol",
    0x0017C54F: "ceil",
    0x0017C61D: "floor",
    0x0017C750: "strncpy",
    0x0017C880: "strstr",
    0x0017CEC0: "memmove (and memcpy)",
    0x0017F100: "strchr",
    0x00180578: "tolower",
}

# A virtual or indirect call no longer blocks: decompiled code makes it through the guest-call registry (spec M20-D2,
# game/include/game/guest.h). A call through the kernel thunk table still does.
BLOCKING_KINDS = {"import": "a kernel import"}


def read_csv(path):
    return list(csv.DictReader(path.read_text(encoding="utf-8").splitlines()))


def load_functions(symbols):
    """{address: (size, origin)} of every function: functions.csv's and discovered_functions.csv's."""
    out = {}
    for name in ("functions.csv", "discovered_functions.csv"):
        path = symbols / name
        if path.exists():
            for row in read_csv(path):
                out[int(row["address"], 16)] = (int(row["size"]), row["origin"])
    return out


def load_references(symbols):
    """{caller: [(kind, target or None, detail)]} from calls.csv, for the rows that have a caller."""
    out = defaultdict(list)
    for row in read_csv(symbols / "calls.csv"):
        if not row["caller"]:
            continue
        target = int(row["target"], 16) if row["target"] else None
        out[int(row["caller"], 16)].append((row["kind"], target, row["detail"]))
    return out


def load_xdk_replaced(symbols, libs):
    """The addresses of the XDK functions a library replaces: the names of the xdk_row<...>("Name") rows in
    libs/*/src/*.cpp, looked up in symbols/xdk.csv (spec M20-D3)."""
    names = set()
    for source in Path(libs).glob("*/src/*.cpp"):
        names.update(re.findall(r'xdk_row<[^>]*>\("([A-Za-z_0-9]+)"\)', source.read_text(encoding="utf-8")))
    path = symbols / "xdk.csv"
    if not path.exists():
        return set()
    return {int(row["address"], 16) for row in read_csv(path) if row["name"] in names}


class Frontier:
    def __init__(self, functions, references, replaced, xdk_replaced=()):
        self.functions = functions
        self.references = references
        self.replaced = set(replaced)
        self.xdk_replaced = set(xdk_replaced)

    def is_thunk_to(self, address, portable):
        """True for a function of at most 5 bytes whose only reference is a tail jump to a portable function."""
        size, _ = self.functions.get(address, (0, ""))
        refs = self.references.get(address, [])
        return size <= 5 and len(refs) == 1 and refs[0][0] == "tail" and refs[0][1] in portable

    def portable_set(self, done):
        """The functions decompiled code may reach: `done`, the mapped CRT helpers, the replaced XDK functions, and
        thunks to any of them."""
        portable = set(done) | set(MAPPED_CRT) | self.xdk_replaced
        changed = True
        while changed:
            changed = False
            for a in self.functions:
                if a not in portable and self.is_thunk_to(a, portable):
                    portable.add(a)
                    changed = True
        return portable

    def blockers(self, address, portable):
        """What keeps `address` from being closable: a list of short descriptions (empty when closable)."""
        out = []
        for kind, target, detail in self.references.get(address, []):
            if kind in BLOCKING_KINDS:
                out.append(BLOCKING_KINDS[kind])
            elif kind in ("call", "tail"):
                if target == address or target in portable:
                    continue
                if detail == "inside":
                    out.append(f"a {kind} into the middle of a function at 0x{target:08X}")
                elif target in self.functions:
                    origin = self.functions[target][1]
                    what = "game function" if origin == "game" else f"{origin} function"
                    out.append(f"the {what} 0x{target:08X}")
                else:
                    out.append(f"a {kind} to 0x{target:08X}, which no function starts at")
        return out

    def game_functions(self):
        return sorted(a for a, (_, origin) in self.functions.items() if origin == "game")

    def layers(self, within=None):
        """The bottom-up layers: each one's functions are closable once the layers before it are done. With `within`
        (a predicate on addresses), only those functions may join a layer, so the layers say what one area can close
        on its own, without code outside it that is not decompiled yet."""
        done = set(self.replaced)
        result = []
        while True:
            portable = self.portable_set(done)
            layer = [a for a in self.game_functions()
                     if a not in done and (within is None or within(a)) and not self.blockers(a, portable)]
            if not layer:
                return result
            result.append(layer)
            done.update(layer)


def parse_window(text):
    lo, hi = text.split("-")
    return int(lo, 16), int(hi, 16)


def main(argv):
    args = list(argv)
    symbols, table = DEFAULT_SYMBOLS, DEFAULT_TABLE
    window = None
    show_layers = show_blockers = strict = False
    try:
        while args:
            flag = args.pop(0)
            if flag == "--symbols":
                symbols = Path(args.pop(0))
            elif flag == "--table":
                table = Path(args.pop(0))
            elif flag == "--window":
                window = parse_window(args.pop(0))
            elif flag == "--layers":
                show_layers = True
            elif flag == "--blockers":
                show_blockers = True
            elif flag == "--strict":
                strict = True
            else:
                raise ValueError(flag)
    except (IndexError, ValueError):
        print(__doc__.strip().splitlines()[2], file=sys.stderr)
        return 2

    functions = load_functions(symbols)
    frontier = Frontier(functions, load_references(symbols),
                        decomp_progress.replaced_addresses(decomp_progress.table_text(table)),
                        load_xdk_replaced(symbols, DEFAULT_LIBS))
    in_window = (lambda a: True) if window is None else (lambda a: window[0] <= a < window[1])
    within = in_window if strict and window is not None else None
    lines = []
    if show_layers:
        all_layers = frontier.layers(within)
        total = 0
        for number, layer in enumerate(all_layers, start=1):
            shown = [a for a in layer if in_window(a)]
            if not shown:
                continue   # a layer with nothing in the window (layers keep their whole-program numbers)
            total += len(shown)
            lines.append(f"layer {number}: {len(shown)} functions, {sum(functions[a][0] for a in shown):,} bytes")
            lines.extend(f"  0x{a:08X} {functions[a][0]}" for a in shown)
        lines.append(f"closable: {total} functions")
    else:
        portable = frontier.portable_set(frontier.replaced)
        frontier_now = [a for a in frontier.game_functions()
                        if a not in frontier.replaced and in_window(a) and not frontier.blockers(a, portable)]
        lines.append(f"frontier: {len(frontier_now)} functions, {sum(functions[a][0] for a in frontier_now):,} bytes")
        lines.extend(f"  0x{a:08X} {functions[a][0]}" for a in frontier_now)
    if show_blockers:
        closable = {a for layer in frontier.layers(within) for a in layer}
        portable = frontier.portable_set(frontier.replaced | closable)
        lines.append("blocked:")
        for a in frontier.game_functions():
            if a in frontier.replaced or a in closable or not in_window(a):
                continue
            reasons = frontier.blockers(a, portable)
            lines.append(f"  0x{a:08X} {functions[a][0]}: " + "; ".join(reasons[:3]))
    print("\n".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
