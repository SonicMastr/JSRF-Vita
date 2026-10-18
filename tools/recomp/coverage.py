"""The translation's coverage guard (docs/superpowers/notes/2026-10-18-recomp-table-coverage.md): what the game
reaches through data, and whether each such target has a translation. recomp.py writes the report into the manifest
and fails the generation when a target that must be translated is not, naming each in a `missing` line.

- Every table jump (tables.py): its rows, how they were bounded, and its cases. A case that is a label of its function
  must be decoded there; one that is a tail call must reach code: a translated entry, or a function the build leaves
  to the host (an override, or one of an origin it does not translate).
- Every aligned dword of .rdata and .data that holds a code address, with what lies there: a translated entry, a row of
  a table jump, an instruction start inside a translated function, the inside of a translated instruction, or no
  translated code. Most of those that are not entries are data that happens to look like an address (0x00038000),
  so only vtables must resolve:
- The vtables: from each constructor's `mov dword ptr [reg], imm32` of a data address, the run of code addresses there
  (the rule tools/ghidra/ExportSymbols.java tells a vtable by). Each row is reached by a virtual call, so it must reach
  code as a tail call must. The class with vtable 0x001D1CB0 had 0x000FFFD0 at 0x001D1CBC, which did not, and garage
  free roam stopped at its first draw.
"""
import collections

from capstone import x86

from image import DATA_SECTIONS, is_code_address, section_named


class Report:
    """The manifest's coverage lines, and the targets that fail the generation as (address, why)."""

    def __init__(self):
        self.lines = []
        self.missing = []


def check(translation):
    """The coverage Report of a recomp.Translation."""
    report = Report()
    _check_table_jumps(translation, report)
    _check_data_references(translation, _vtable_rows(translation), report)
    return report


def reaches_code(translation, target):
    """True when a jump to `target` reaches code: its translation, or the host's function for one the build leaves to
    the host (an override, or a known function of an origin it does not translate)."""
    if translation.callee_name(target) is not None or target in translation.overrides:
        return True
    return target in translation.program.functions and target not in translation.functions


def _check_table_jumps(translation, report):
    kinds = collections.Counter()
    cases = tail_calls = 0
    for entry, flow in sorted(translation.flows.items()):
        for site, sw in sorted(flow.switches.items()):
            kinds["bounded" if sw.bounded else "unbounded"] += 1
            cases += len(sw.targets)
            tail_calls += len(sw.outside)
            parts = [f"{len(sw.targets)} cases", f"{len(sw.outside)} tail calls"]
            if sw.zero:
                parts.append("a zero row")
            if sw.not_code:
                parts.append(f"{len(sw.not_code)} rows that are not code")
            report.lines.append(f"table 0x{site:08X} in 0x{entry:08X}: {len(sw.rows)} rows at 0x{sw.table:08X}, "
                                f"{sw.bound}; " + ", ".join(parts))
            for t in sw.targets:
                if t not in flow.insns:
                    report.missing.append((t, f"case of the table jump at 0x{site:08X}, not decoded in its function"))
            for t in sw.outside:
                if not reaches_code(translation, t):
                    report.missing.append((t, f"tail call of the table jump at 0x{site:08X}, with no translation"))
    report.lines.append(f"coverage: {sum(kinds.values())} table jumps ({kinds['bounded']} bounded, "
                        f"{kinds['unbounded']} unbounded), {cases} cases, {tail_calls} tail calls")


def _vtable_rows(translation):
    """{row's address: its vtable's} for every vtable: the run of code addresses from each data address a constructor
    stores at [reg] (`mov dword ptr [reg], imm32`)."""
    image = translation.image
    starts = set()
    for flow in translation.flows.values():
        for insn in flow.insns.values():
            if insn.mnemonic != "mov" or len(insn.operands) != 2:
                continue
            dst, src = insn.operands
            if (dst.type == x86.X86_OP_MEM and dst.size == 4 and dst.mem.base != 0 and dst.mem.index == 0
                    and dst.mem.disp == 0 and dst.mem.segment == 0 and src.type == x86.X86_OP_IMM
                    and section_named(image, src.imm & 0xFFFFFFFF, DATA_SECTIONS)):
                starts.add(src.imm & 0xFFFFFFFF)
    rows = {}
    for vtable in sorted(starts):
        site = vtable
        while (site not in rows and section_named(image, site, DATA_SECTIONS)
               and is_code_address(image, image.dword(site))):
            rows[site] = vtable
            site += 4
    return rows


def _check_data_references(translation, vtables, report):
    image = translation.image
    starts, insides = {}, {}   # instruction address -> the function it is in; inner byte -> the same
    for entry, flow in translation.flows.items():
        for a, insn in flow.insns.items():
            starts.setdefault(a, entry)
            for k in range(1, insn.size):
                insides.setdefault(a + k, entry)
    table_rows = {}   # a table jump's row's address -> the jump
    for flow in translation.flows.values():
        for site, sw in flow.switches.items():
            for row in range(sw.start, sw.end, 4):
                table_rows[row] = site
    counts = collections.Counter()
    for vaddr, vsize, raw, rawsize, name in image.sections:
        if name not in DATA_SECTIONS:
            continue
        for site in range((vaddr + 3) & ~3, vaddr + min(vsize, rawsize) - 3, 4):
            value = image.dword(site)
            if not is_code_address(image, value):
                continue
            if value in translation.flows:
                kind, detail = "entry", ""
            elif site in table_rows:
                kind, detail = "table row", f" of the jump at 0x{table_rows[site]:08X}"
            elif value in starts:
                kind, detail = "instruction start inside a function", f" 0x{starts[value]:08X}"
            elif value in insides:
                kind, detail = "inside an instruction", f" of 0x{insides[value]:08X}"
            else:
                kind, detail = "no translated code", ""
            counts[kind] += 1
            if site in vtables:
                detail += f" (vtable 0x{vtables[site]:08X})"
                if not reaches_code(translation, value):
                    report.missing.append((value, f"row 0x{site:08X} of the vtable at 0x{vtables[site]:08X}, with no "
                                                  f"translation"))
            report.lines.append(f"data 0x{site:08X} -> 0x{value:08X}: {kind}{detail}")
    report.lines.append("coverage: " + ", ".join(f"{n} data references to {kind}" for kind, n in sorted(counts.items()))
                        + f"; {len(vtables)} vtable rows")
