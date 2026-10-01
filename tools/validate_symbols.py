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


def check_fs_accesses(d):
    header = ["address", "length", "bytes", "disasm", "fs_offset", "function_address", "function", "class"]
    rows = load(d, "fs_accesses.csv", header)
    check_sorted("fs_accesses.csv", rows)
    tib = 0
    for r in rows:
        if r["class"] not in {"tib", "kpcr", "dynamic"}:
            fail(f"fs_accesses.csv: {r['address']} bad class {r['class']!r}")
        if not re.fullmatch(r"[0-9A-F]+", r["bytes"]) or len(r["bytes"]) != 2 * int(r["length"]):
            fail(f"fs_accesses.csv: {r['address']} bytes/length mismatch")
        if r["class"] == "dynamic":
            if r["fs_offset"] != "":
                fail(f"fs_accesses.csv: {r['address']} dynamic row must have empty fs_offset")
        elif not ADDR.match(r["fs_offset"]):
            fail(f"fs_accesses.csv: {r['address']} bad fs_offset {r['fs_offset']!r}")
        elif (r["fs_offset"] == "0x00000000") != (r["class"] == "tib"):
            fail(f"fs_accesses.csv: {r['address']} class {r['class']} does not match offset {r['fs_offset']}")
        if r["function_address"] and not ADDR.match(r["function_address"]):
            fail(f"fs_accesses.csv: {r['address']} bad function_address")
        tib += r["class"] == "tib"
    if tib < 800:
        fail(f"fs_accesses.csv: only {tib} tib rows, expected at least 800 (SEH frames)")
    by_addr = {r["address"]: r for r in rows}
    expect(by_addr, "fs_accesses.csv", "0x0017E3F8", length="8", bytes="640FB60524000000", fs_offset="0x00000024", **{"class": "kpcr"})
    expect(by_addr, "fs_accesses.csv", "0x0017E40E", length="6", bytes="64A128000000", fs_offset="0x00000028", **{"class": "kpcr"})
    expect(by_addr, "fs_accesses.csv", "0x0017E41F", length="7", bytes="648B0D04000000", fs_offset="0x00000004", **{"class": "kpcr"})
    expect(by_addr, "fs_accesses.csv", "0x00147FA7", fs_offset="0x00000028", **{"class": "kpcr"})


def check_header_refs(d):
    rows = load(d, "header_refs.csv", ["address", "function", "target", "ref_type"])
    check_sorted("header_refs.csv", rows, unique=False)
    for r in rows:
        if not ADDR.match(r["target"]) or not (0x10000 <= int(r["target"], 16) <= 0x10FFF):
            fail(f"header_refs.csv: {r['address']} target {r['target']!r} outside the header page")


def check_xdk(d):
    rows = load(d, "xdk.csv", ["address", "name", "library", "callconv", "redirect", "prologue"])
    check_sorted("xdk.csv", rows)
    funcs = {r["address"]: r for r in load(d, "functions.csv", ["address", "size", "name", "section", "origin"])}
    for r in rows:
        a = r["address"]
        if r["library"] not in {"D3D8", "DSOUND", "XAPILIB", "XGRAPHC", "CRT"}:
            fail(f"xdk.csv: {a} bad library {r['library']!r}")
        if r["callconv"] not in {"stdcall", "cdecl", "thiscall", "fastcall", "unknown"}:
            fail(f"xdk.csv: {a} bad callconv {r['callconv']!r}")
        if r["redirect"] not in {"yes", "no"}:
            fail(f"xdk.csv: {a} bad redirect {r['redirect']!r}")
        if not re.fullmatch(r"(?:[0-9A-F]{2}){5,}", r["prologue"]):
            fail(f"xdk.csv: {a} prologue must be at least 5 hex bytes")
        if r["library"] == "CRT" and r["redirect"] != "no":
            fail(f"xdk.csv: {a} is CRT but redirect={r['redirect']}")
        f = funcs.get(a)
        if f is None or f["origin"] not in {"xdk", "crt"}:
            fail(f"xdk.csv: {a} is not an xdk/crt function in functions.csv")
    by_addr = {r["address"]: r for r in rows}
    expect(by_addr, "xdk.csv", "0x0018E930", name="D3DDevice_SetRenderState_Simple", library="D3D8")
    expect(by_addr, "xdk.csv", "0x00198F10", name="D3DDevice_Swap", library="D3D8", redirect="yes")
    expect(by_addr, "xdk.csv", "0x001A0D9C", name="DirectSoundCreate", library="DSOUND", redirect="yes")
    expect(by_addr, "xdk.csv", "0x00148023", redirect="no")   # the XBE entry must run unmodified (spec 6.2 step 7)
    # Invariants of the host's 5-byte JMP patch (overrides must not break them).
    starts = sorted(int(a, 16) for a in funcs)
    for a, r in by_addr.items():
        if r["redirect"] != "yes":
            continue
        f = funcs.get(a)
        if f is not None and f["size"].isdigit() and int(f["size"]) < 5:
            fail(f"xdk.csv: {a} is redirect=yes but only {f['size']} bytes long")
        v = int(a, 16)
        for s in starts:
            if v < s < v + 5:
                fail(f"xdk.csv: {a} is redirect=yes but another function starts at 0x{s:08X} inside its 5-byte patch")
    overrides = load(d, "redirect_overrides.csv", ["address", "redirect", "reason"])
    for o in overrides:
        r = by_addr.get(o["address"])
        if r is None or r["redirect"] != o["redirect"]:
            fail(f"redirect_overrides.csv: {o['address']} override not reflected in xdk.csv")
    # Every kpcr fs: site the host will rewrite (i.e. not inside a redirect=yes function) must use a
    # form host/patch/fs_rewrite.cpp supports: A1/A3 moffs, or 8B/89/0FB6/0FB7 with modrm 00-reg-101, reg != ESP.
    supported = re.compile(r"^64(A1|A3|8B(05|0D|15|1D|2D|35|3D)|89(05|0D|15|1D|2D|35|3D)|0FB[67](05|0D|15|1D|2D|35|3D))")
    redirected = {a for a, r in by_addr.items() if r["redirect"] == "yes"}
    fs_header = ["address", "length", "bytes", "disasm", "fs_offset", "function_address", "function", "class"]
    for s in load(d, "fs_accesses.csv", fs_header):
        if s["class"] == "kpcr" and s["function_address"] not in redirected and not supported.match(s["bytes"]):
            fail(f"fs_accesses.csv: kpcr site {s['address']} ({s['disasm']}) uses a form the rewriter does not support")


def check_coverage(d):
    p = d / "xdk_coverage.md"
    if not p.exists():
        fail("xdk_coverage.md: missing")
    elif not p.read_text(encoding="utf-8").startswith("# XDK coverage"):
        fail("xdk_coverage.md: must start with '# XDK coverage'")


CHECKS = [check_functions, check_kernel_imports, check_fs_accesses, check_header_refs, check_xdk, check_coverage]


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
