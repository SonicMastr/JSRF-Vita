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

# Every address column is written as 0x%08X: "0x", then exactly 8 UPPERCASE hex digits (spec §12.1).
ADDR = re.compile(r"^0x[0-9A-F]{8}$")
# Names Ghidra generates for switch cases, jump labels and the like. This is a SUBSET of isGeneratedName()
# in ExportSymbols.java: FUN_ and thunk_FUN_ are intentionally omitted, because an unnamed function inside
# an XDK section is legitimately origin "xdk" (the section decides the library first, spec §12.1) and this
# check does not look at sections. The listed names are never library function names, so a function with
# one must not be origin "xdk".
GENERATED = re.compile(r"^(caseD_|switchD_|LAB_)|^default$")
# XBE sections that hold only XDK library code (spec §4). Same set as XDK_SECTIONS in ExportSymbols.java.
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
    # The committed exports must be LF-only so that re-running the export is byte-identical (spec §12.1).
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
    # Rows must be in ascending address order (spec §12.1). unique=False allows repeated addresses, which
    # header_refs.csv has when one instruction makes several references.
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
    # Asserts that the row at `addr` exists and has the given column values (a verified Ghidra fact).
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
    # spec §4: the XBE has 5,988 functions, so a much smaller export means the Ghidra analysis was incomplete.
    if len(rows) < 5000:
        fail(f"functions.csv: only {len(rows)} rows, expected more than 5000")
    for r in rows:
        if r["origin"] not in {"xdk", "crt", "game"}:
            fail(f"functions.csv: {r['address']} has bad origin {r['origin']!r}")
        if not r["size"].isdigit() or int(r["size"]) <= 0:
            fail(f"functions.csv: {r['address']} has bad size {r['size']!r}")
    # "FID_conflict:<name>" is Ghidra's Function ID analyzer marking an ambiguous library match; the
    # exporter strips the marker before classifying (ExportSymbols.libraryOf, spec §12.1). These checks make
    # sure that happened: a stripped name starting with "_" or "?" is a CRT name, and any other
    # FID_conflict function may only be "xdk" when it sits in an XDK section (otherwise the name-prefix
    # fallback "anything else -> XAPILIB" has misfiled it).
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
    # Spot checks of functions Ghidra's XBE loader named from the XDK 4134 symbols (spec §4): a D3D8 function
    # that takes its arguments in registers, the D3D frame-present call and DSOUND's creation entry point.
    expect(by_addr, "functions.csv", "0x0018E930", name="D3DDevice_SetRenderState_Simple", section="D3D", origin="xdk")
    expect(by_addr, "functions.csv", "0x00198F10", name="D3DDevice_Swap", origin="xdk")
    expect(by_addr, "functions.csv", "0x001A0D9C", name="DirectSoundCreate", origin="xdk")
    # The XBE entry point (spec §4) is XAPI's startup routine and must exist as a function.
    if "0x00148023" not in by_addr:
        fail("functions.csv: no function at the XBE entry point 0x00148023")


# slot -> (ordinal, name), decoded from the raw thunk table at 0x001C3F60 (spec §4; slot 0 = ordinal 187
# NtClose is also the spec §12.1 acceptance criterion). They cover a function, a data export
# (ExEventObjectType, 16) and the last slot.
KERNEL_SPOT_CHECKS = {0: (187, "NtClose"), 1: (190, "NtCreateFile"), 15: (16, "ExEventObjectType"),
                      119: (95, "KeBugCheck")}


def check_kernel_imports(d):
    rows = load(d, "kernel_imports.csv", ["slot", "thunk_address", "ordinal", "name"])
    # spec §4: the kernel thunk table has exactly 120 imports.
    if len(rows) != 120:
        fail(f"kernel_imports.csv: {len(rows)} rows, expected 120")
    seen = set()
    for i, r in enumerate(rows):
        if r["slot"] != str(i):
            fail(f"kernel_imports.csv: row {i} has slot {r['slot']}")
        # Slots are consecutive 4-byte entries starting at the thunk table address 0x001C3F60 (spec §4).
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
    # class tib = fs:[0] (left alone), kpcr = other fixed offset (rewritten), dynamic = register-relative.
    # bytes are the instruction's hex bytes, so they must be 2 hex digits per byte of `length`.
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
    # spec §4: about 1,000 fs: instructions, most of them fs:[0] SEH frame setup/teardown; far fewer tib
    # rows means the instruction scan missed code.
    if tib < 800:
        fail(f"fs_accesses.csv: only {tib} tib rows, expected at least 800 (SEH frames)")
    by_addr = {r["address"]: r for r in rows}
    # The CRT's TLS access sequence (spec §4: 0x17E3F8-0x17E42F) and XAPI's thread-id helper:
    #   0x17E3F8  movzx eax, byte fs:[0x24]   (64 0F B6 05 24 00 00 00)  KPCR.Irql
    #   0x17E40E  mov eax, fs:[0x28]          (64 A1 28 00 00 00)        Prcb.CurrentThread
    #   0x17E41F  mov ecx, fs:[0x04]          (64 8B 0D 04 00 00 00)     NT_TIB.StackBase
    #   0x147FA7  mov eax, fs:[0x28]          (64 A1 28 00 00 00)        XAPI's thread-id helper, which then
    #                                                                    reads [CurrentThread + 0x12C]
    expect(by_addr, "fs_accesses.csv", "0x0017E3F8", length="8", bytes="640FB60524000000", fs_offset="0x00000024", **{"class": "kpcr"})
    expect(by_addr, "fs_accesses.csv", "0x0017E40E", length="6", bytes="64A128000000", fs_offset="0x00000028", **{"class": "kpcr"})
    expect(by_addr, "fs_accesses.csv", "0x0017E41F", length="7", bytes="648B0D04000000", fs_offset="0x00000004", **{"class": "kpcr"})
    expect(by_addr, "fs_accesses.csv", "0x00147FA7", fs_offset="0x00000028", **{"class": "kpcr"})


def check_header_refs(d):
    rows = load(d, "header_refs.csv", ["address", "function", "target", "ref_type"])
    check_sorted("header_refs.csv", rows, unique=False)
    for r in rows:
        # Targets are in the XBE header page: base 0x10000 up to 0x10FFF (spec §6.1, 12.1).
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
        # The prologue covers whole instructions totalling at least the 5 bytes of a JMP rel32 (spec §12.1).
        if not re.fullmatch(r"(?:[0-9A-F]{2}){5,}", r["prologue"]):
            fail(f"xdk.csv: {a} prologue must be at least 5 hex bytes")
        # The original CRT runs natively, so it is never redirected (spec §12.1).
        if r["library"] == "CRT" and r["redirect"] != "no":
            fail(f"xdk.csv: {a} is CRT but redirect={r['redirect']}")
        f = funcs.get(a)
        if f is None or f["origin"] not in {"xdk", "crt"}:
            fail(f"xdk.csv: {a} is not an xdk/crt function in functions.csv")
    by_addr = {r["address"]: r for r in rows}
    # Same spot-check functions as in functions.csv. Swap and DirectSoundCreate are entry points the game
    # calls, so they must be redirect=yes (spec §12.1: "every game-reachable XDK entry point").
    expect(by_addr, "xdk.csv", "0x0018E930", name="D3DDevice_SetRenderState_Simple", library="D3D8")
    expect(by_addr, "xdk.csv", "0x00198F10", name="D3DDevice_Swap", library="D3D8", redirect="yes")
    expect(by_addr, "xdk.csv", "0x001A0D9C", name="DirectSoundCreate", library="DSOUND", redirect="yes")
    # The XBE entry (XAPI startup) runs natively as the first guest code (spec §6.2 step 7), so patching it
    # away would break boot. The thread start routine 0x00147FB4 is the other native root (AGENTS.md).
    expect(by_addr, "xdk.csv", "0x00148023", redirect="no")
    # Invariants of the host's 5-byte JMP patch (overrides must not break them): the function must be at
    # least 5 bytes long, and no other function may start inside the 5 bytes being overwritten.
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
    # Every hand-written override must actually have taken effect in the generated xdk.csv.
    overrides = load(d, "redirect_overrides.csv", ["address", "redirect", "reason"])
    for o in overrides:
        r = by_addr.get(o["address"])
        if r is None or r["redirect"] != o["redirect"]:
            fail(f"redirect_overrides.csv: {o['address']} override not reflected in xdk.csv")
    # Every kpcr fs: site the host will rewrite (i.e. not inside a redirect=yes function) must use a
    # form host/patch/fs_rewrite.cpp supports: A1/A3 moffs, or 8B/89/0FB6/0FB7 with modrm 00-reg-101, reg != ESP.
    # In hex: prefix 64, then A1 | A3 | (8B | 89 | 0FB6 | 0FB7) followed by a modrm byte of mod=00, rm=101.
    # The modrm values 05,0D,15,1D,2D,35,3D are reg = EAX,ECX,EDX,EBX,EBP,ESI,EDI; 25 (ESP) is excluded.
    supported = re.compile(r"^64(A1|A3|8B(05|0D|15|1D|2D|35|3D)|89(05|0D|15|1D|2D|35|3D)|0FB[67](05|0D|15|1D|2D|35|3D))")
    redirected = {a for a, r in by_addr.items() if r["redirect"] == "yes"}
    fs_header = ["address", "length", "bytes", "disasm", "fs_offset", "function_address", "function", "class"]
    for s in load(d, "fs_accesses.csv", fs_header):
        if s["class"] == "kpcr" and s["function_address"] not in redirected and not supported.match(s["bytes"]):
            fail(f"fs_accesses.csv: kpcr site {s['address']} ({s['disasm']}) uses a form the rewriter does not support")


def check_coverage(d):
    # xdk_coverage.md is generated prose, not data; only its presence and title are checked.
    p = d / "xdk_coverage.md"
    if not p.exists():
        fail("xdk_coverage.md: missing")
    elif not p.read_text(encoding="utf-8").startswith("# XDK coverage"):
        fail("xdk_coverage.md: must start with '# XDK coverage'")


def check_game_patches(d):
    # Hand-written (M4b plan Task 6): game-code sites deterministic mode replaces with a JMP (spec M4b-D6). `bytes` are
    # the leading bytes the host checks before writing the 5-byte JMP, so at least 5, ending on an instruction boundary
    # (survey section 9.1).
    rows = load(d, "game_patches.csv", ["address", "name", "bytes", "reason"])
    check_sorted("game_patches.csv", rows)
    names = set()
    for r in rows:
        b = r["bytes"]
        if len(b) < 10 or len(b) % 2 or any(c not in "0123456789ABCDEF" for c in b):
            fail(f"game_patches.csv: {r['address']} bytes must be at least 5 upper-case hex bytes")
        if r["name"] in names:
            fail(f"game_patches.csv: {r['name']} appears twice")
        names.add(r["name"])
        if not r["reason"]:
            fail(f"game_patches.csv: {r['address']} has no reason")
    by_addr = {r["address"]: r for r in rows}
    expect(by_addr, "game_patches.csv", "0x0013B0A0", name="cri_lock", bytes="A1A0EF250085C0752A566AFE")
    expect(by_addr, "game_patches.csv", "0x0013B0E0", name="cri_unlock", bytes="FF0DA0EF25007519A1E0D02700")
    expect(by_addr, "game_patches.csv", "0x0013B110", name="cri_server_handshake", bytes="56C705A4EF25000100000033F6")
    expect(by_addr, "game_patches.csv", "0x0015FA10", name="vblank_counter_read", bytes="A174512600C3")
    expect(by_addr, "game_patches.csv", "0x0015FA20", name="draw_tick", bytes="0F31C3EB0B8DA424000000008D642400")
    # No fs: site may sit under a patch: the fs: pass would rewrite bytes the JMP then overwrites.
    fs_header = ["address", "length", "bytes", "disasm", "fs_offset", "function_address", "function", "class"]
    fs_sites = [int(s["address"], 16) for s in load(d, "fs_accesses.csv", fs_header)]
    for r in rows:
        start = int(r["address"], 16)
        end = start + len(r["bytes"]) // 2
        for s in fs_sites:
            if start <= s < end:
                fail(f"game_patches.csv: {r['address']} covers the fs: site 0x{s:08X}")


def check_library_overrides(d):
    # library_overrides.csv (spec M11-D5) names the library of functions Ghidra left unnamed, from the CRT survey
    # (docs/superpowers/notes/2026-10-06-m11-crt-survey.md). The exporter reads it, so each override must show in
    # functions.csv's origin and in xdk.csv's library column (xdk.csv lists the CRT's functions too).
    rows = load(d, "library_overrides.csv", ["address", "library", "reason"])
    check_sorted("library_overrides.csv", rows)
    funcs = {r["address"]: r for r in load(d, "functions.csv", ["address", "size", "name", "section", "origin"])}
    xdk = {r["address"]: r for r in load(d, "xdk.csv", ["address", "name", "library", "callconv", "redirect", "prologue"])}
    for o in rows:
        a, library = o["address"], o["library"]
        if library not in {"D3D8", "DSOUND", "XAPILIB", "XGRAPHC", "CRT"}:
            fail(f"library_overrides.csv: {a} bad library {library!r}")
            continue
        if not o["reason"]:
            fail(f"library_overrides.csv: {a} has no reason")
        origin = "crt" if library == "CRT" else "xdk"
        f = funcs.get(a)
        if f is None:
            fail(f"library_overrides.csv: {a} is not a function in functions.csv")
        elif f["origin"] != origin:
            fail(f"library_overrides.csv: {a} override not reflected in functions.csv (origin {f['origin']})")
        x = xdk.get(a)
        if x is None or x["library"] != library:
            fail(f"library_overrides.csv: {a} override not reflected in xdk.csv")


# calls.csv's kinds (spec M12-D1) and the detail each carries.
CALL_KINDS = {"call", "tail", "vcall", "indirect", "import", "data", "imm"}
HEX = re.compile(r"^0x[0-9A-F]+$")
EVIDENCE = re.compile(r"^(call|data|imm)@0x[0-9A-F]{8}$")


def check_discovered(d):
    # discovered_functions.csv (spec M12-D2): functions Ghidra never defined, found from the references to them. They
    # must not overlap one another or a functions.csv row, since each byte of code belongs to one function.
    header = ["address", "size", "section", "origin", "evidence"]
    rows = load(d, "discovered_functions.csv", header)
    check_sorted("discovered_functions.csv", rows)
    funcs = load(d, "functions.csv", ["address", "size", "name", "section", "origin"])
    spans = []
    for r in rows:
        if not r["size"].isdigit() or int(r["size"]) == 0:
            fail(f"discovered_functions.csv: {r['address']} bad size {r['size']!r}")
            continue
        if r["origin"] not in {"game", "xdk", "crt"}:
            fail(f"discovered_functions.csv: {r['address']} bad origin {r['origin']!r}")
        if not EVIDENCE.match(r["evidence"]):
            fail(f"discovered_functions.csv: {r['address']} bad evidence {r['evidence']!r}")
        spans.append((int(r["address"], 16), int(r["size"]), "discovered_functions.csv"))
    for f in funcs:
        if ADDR.match(f["address"]) and f["size"].isdigit():
            spans.append((int(f["address"], 16), int(f["size"]), "functions.csv"))
    spans.sort()
    for (a, size, file_a), (b, _, file_b) in zip(spans, spans[1:]):
        if b < a + size and "discovered_functions.csv" in (file_a, file_b):
            fail(f"discovered_functions.csv: 0x{a:08X} ({file_a}) overlaps 0x{b:08X} ({file_b})")


def check_calls(d):
    # calls.csv (spec M12-D1): one row per reference to code, sorted by (site, kind, target). A call or tail jump marked
    # "entry" must land on a function of functions.csv or discovered_functions.csv.
    rows = load(d, "calls.csv", ["site", "caller", "target", "kind", "detail"])
    entries = {r["address"] for r in load(d, "functions.csv", ["address", "size", "name", "section", "origin"])}
    entries |= {r["address"] for r in load(d, "discovered_functions.csv",
                                           ["address", "size", "section", "origin", "evidence"])}
    prev = None
    for r in rows:
        site, kind, target, detail = r["site"], r["kind"], r["target"], r["detail"]
        if not ADDR.match(site) or (r["caller"] and not ADDR.match(r["caller"])):
            fail(f"calls.csv: bad site or caller at {site!r}")
            continue
        if kind not in CALL_KINDS:
            fail(f"calls.csv: {site} bad kind {kind!r}")
            continue
        key = (site, kind, target)
        if prev is not None and key < prev:
            fail(f"calls.csv: not sorted at {site}")
        prev = key
        needs_target = kind not in {"vcall", "indirect"}
        if needs_target != bool(ADDR.match(target)) or (not needs_target and target):
            fail(f"calls.csv: {site} {kind} has target {target!r}")
        expected = {"call": {"entry", "inside"}, "tail": {"entry", "inside"}, "data": {"vtable", "table"},
                    "imm": {""}, "indirect": {""}}
        if kind in expected and detail not in expected[kind]:
            fail(f"calls.csv: {site} {kind} has detail {detail!r}")
        if kind == "vcall" and not HEX.match(detail):
            fail(f"calls.csv: {site} vcall has detail {detail!r}")
        if kind == "import" and not detail.isdigit():
            fail(f"calls.csv: {site} import has detail {detail!r}")
        if kind in {"call", "tail"} and detail == "entry" and target not in entries:
            fail(f"calls.csv: {site} {kind} to {target} is marked entry but no function starts there")


CHECKS = [check_functions, check_kernel_imports, check_fs_accesses, check_header_refs, check_xdk, check_coverage,
          check_game_patches, check_library_overrides, check_discovered, check_calls]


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
