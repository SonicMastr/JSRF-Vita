#!/usr/bin/env python3
"""Validate symbols/* against the format rules and verified facts in
docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md (§4, §12.1).

Usage: python tools/validate_symbols.py <symbols-dir>
Exits 0 when everything checks out, 1 otherwise (every problem is printed).
"""
import csv
import io
import re
import sys
from pathlib import Path

ADDR = re.compile(r"^0x[0-9A-F]{8}$")
GENERATED = re.compile(r"^(caseD_|switchD_|LAB_)|^default$")
XDK_SECTIONS = {"D3D", "DSOUND", "XGRPH", "XPP"}
problems = []


def fail(msg):
    problems.append(msg)


def load(dirpath, name, header):
    """Returns the rows of dirpath/name as dicts, after checking LF-only and the exact header."""
    path = dirpath / name
    if not path.exists():
        fail(f"{name}: missing")
        return []
    raw = path.read_bytes()
    if b"\r" in raw:
        fail(f"{name}: contains CR characters (must be LF only)")
    rows = list(csv.reader(io.StringIO(raw.decode("utf-8"), newline="")))
    if not rows or rows[0] != header:
        fail(f"{name}: header must be {','.join(header)}, got {rows[0] if rows else 'nothing'}")
        return []
    out = []
    for i, r in enumerate(rows[1:], start=2):
        if len(r) != len(header):
            fail(f"{name}: line {i} has {len(r)} fields, expected {len(header)}")
            continue
        out.append(dict(zip(header, r)))
    return out


def check_sorted(name, rows, key="address", unique=True):
    prev = -1
    for r in rows:
        a = r[key]
        if not ADDR.match(a):
            fail(f"{name}: bad {key} {a!r}")
            continue
        v = int(a, 16)
        if v < prev or (unique and v == prev):
            fail(f"{name}: not sorted{'/unique' if unique else ''} at {a}")
        prev = v


def expect(by_addr, file, addr, **fields):
    r = by_addr.get(addr)
    if r is None:
        fail(f"{file}: expected a row at {addr}")
        return
    for k, v in fields.items():
        if r[k] != v:
            fail(f"{file}: {addr} has {k}={r[k]!r}, expected {v!r}")


def check_functions(d):
    rows = load(d, "functions.csv", ["address", "size", "name", "section", "origin"])
    check_sorted("functions.csv", rows)
    if len(rows) < 5000:
        fail(f"functions.csv: only {len(rows)} rows, expected more than 5000")
    for r in rows:
        if r["origin"] not in {"xdk", "crt", "game"}:
            fail(f"functions.csv: {r['address']} has bad origin {r['origin']!r}")
        if not r["size"].isdigit() or int(r["size"]) <= 0:
            fail(f"functions.csv: {r['address']} has bad size {r['size']!r}")
    for r in rows:
        name, addr = r["name"], r["address"]
        if name.startswith("FID_conflict:"):
            stripped = name[len("FID_conflict:"):]
            if stripped.startswith(("_", "?")):
                if r["origin"] != "crt":
                    fail(f"functions.csv: {addr} {name!r} has origin {r['origin']!r}, expected 'crt'")
            elif r["origin"] == "xdk" and r["section"] not in XDK_SECTIONS:
                fail(f"functions.csv: {addr} {name!r} is origin xdk outside an XDK section")
        elif GENERATED.match(name) and r["origin"] == "xdk":
            fail(f"functions.csv: {addr} generated name {name!r} must not be origin xdk")
    by_addr = {r["address"]: r for r in rows}
    expect(by_addr, "functions.csv", "0x0018E930", name="D3DDevice_SetRenderState_Simple", section="D3D", origin="xdk")
    expect(by_addr, "functions.csv", "0x00198F10", name="D3DDevice_Swap", origin="xdk")
    expect(by_addr, "functions.csv", "0x001A0D9C", name="DirectSoundCreate", origin="xdk")
    if "0x00148023" not in by_addr:
        fail("functions.csv: no function at the XBE entry point 0x00148023")


# slot -> (ordinal, name), decoded from the raw thunk table (spec §4).
KERNEL_SPOT_CHECKS = {0: (187, "NtClose"), 1: (190, "NtCreateFile"), 15: (16, "ExEventObjectType"),
                      119: (95, "KeBugCheck")}


def check_kernel_imports(d):
    rows = load(d, "kernel_imports.csv", ["slot", "thunk_address", "ordinal", "name"])
    if len(rows) != 120:
        fail(f"kernel_imports.csv: {len(rows)} rows, expected 120")
    seen = set()
    for i, r in enumerate(rows):
        if r["slot"] != str(i):
            fail(f"kernel_imports.csv: row {i} has slot {r['slot']}")
        want = f"0x{0x001C3F60 + 4 * i:08X}"
        if r["thunk_address"] != want:
            fail(f"kernel_imports.csv: slot {i} thunk_address {r['thunk_address']}, expected {want}")
        if not r["ordinal"].isdigit():
            fail(f"kernel_imports.csv: slot {i} bad ordinal {r['ordinal']!r}")
            continue
        o = int(r["ordinal"])
        if not r["name"]:
            fail(f"kernel_imports.csv: slot {i} has an empty name")
        if o in seen:
            fail(f"kernel_imports.csv: ordinal {o} imported twice")
        seen.add(o)
    for slot, (ordinal, name) in KERNEL_SPOT_CHECKS.items():
        if slot < len(rows):
            r = rows[slot]
            if r["ordinal"] != str(ordinal) or r["name"] != name:
                fail(f"kernel_imports.csv: slot {slot} is {r['ordinal']} {r['name']!r}, expected {ordinal} {name}")


CHECKS = [check_functions, check_kernel_imports]


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    d = Path(sys.argv[1])
    for check in CHECKS:
        check(d)
    for p in problems:
        print("FAIL:", p)
    if not problems:
        print("symbols OK")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
