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
- Every call table: `call dword ptr [index*4 + table]`, or `mov reg, dword ptr [index*4 + table]` and a call of (or
  jump to) the register. Its rows are bounded as a table jump's are (tables.find_bound); with no bound, they are the run
  of code addresses and zeros from the table's address, up to another table. Each code address must reach code.
- Every function pointer the code calls through (`call dword ptr [variable]`, `jmp dword ptr [variable]`, outside the
  kernel's thunk table): the variable's initial value and each code address the translation stores there with
  `mov dword ptr [variable], imm32` must reach code (CRI's callbacks at 0x0026A480 and 0x0026A484).
- Every routine handed to a function that calls it later (REGISTRARS): each code address pushed as one of its routine
  arguments, or stored into the record it takes in the block before the call, must reach code (CreateThread's start
  routines, _atexit's handlers, the kernel's DPC routines).
What the guard does not require (a run of a table jump with no bound past the rows it read, a value a register stores
into a function pointer, an exception handler, data that only looks like an address) is in the note.
"""
import collections
import csv
from pathlib import Path

from capstone import x86

import flow as fl
import tables
from image import DATA_SECTIONS, THUNK_COUNT, THUNK_TABLE, is_code_address, section_named

OP_REG, OP_IMM, OP_MEM = x86.X86_OP_REG, x86.X86_OP_IMM, x86.X86_OP_MEM

# Functions that keep a routine they are given and call it later, by their names in symbols/functions.csv (XAPI's,
# the CRT's) and symbols/kernel_imports.csv (the kernel's exports), with the positions of their routine arguments
# (0 the first, pushed last): XAPI's CreateThread (lpStartAddress) and the kernel's PsCreateSystemThreadEx
# (StartRoutine, SystemRoutine) start a thread at one, _atexit calls it at exit, KeInitializeDpc, KeInitializeApc,
# KeInitializeInterrupt and NtQueueApcThread make it a DPC, APC or interrupt routine, and KeSynchronizeExecution calls
# it at once (its first argument is the interrupt object: DSOUND's at 0x001BA680, pushed at 0x001A7294, is data).
# HalRegisterShutdownNotification and XRegisterThreadNotifyRoutine take a record whose routine the caller stores into
# it just before (no position: the code addresses stored in the block).
REGISTRARS = {"CreateThread": (2,), "_atexit": (0,), "PsCreateSystemThreadEx": (5, 9), "KeInitializeDpc": (1,),
              "KeInitializeApc": (2, 3, 4), "KeInitializeInterrupt": (1,), "NtQueueApcThread": (1,),
              "KeSynchronizeExecution": (1,), "HalRegisterShutdownNotification": (),
              "XRegisterThreadNotifyRoutine": ()}
MAX_BLOCK = 32       # instructions searched back from a registrar's call for its arguments
MAX_CALL_AFTER = 8   # instructions searched on from a row's load for the call of its register


class Report:
    """The manifest's coverage lines, and the targets that fail the generation as (address, why)."""

    def __init__(self):
        self.lines = []
        self.missing = []


def check(translation):
    """The coverage Report of a recomp.Translation."""
    report = Report()
    _check_table_jumps(translation, report)
    vtables = _vtable_rows(translation)
    _check_data_references(translation, vtables, report)
    report.lines.append("coverage: " + "; ".join((_check_call_tables(translation, vtables, report),
                                                    _check_function_pointers(translation, report),
                                                    _check_registered_routines(translation, report))))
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


def _is_branch(insn):
    """True when `insn` may pass control elsewhere than to the next instruction: a jump, call, return or loop."""
    m = insn.mnemonic
    return m.startswith("j") or m.startswith("loop") or m in ("call", "ret", "retn", "int3", "hlt", "ud2")


def _register_called_after(flow, site, register):
    """True when the instructions after the row's load at `site` call or jump to `register` before they change it,
    along the fall-through of any conditional jump: `mov eax, [eax*4 + table] ; test eax, eax ; je skip ; call eax`
    (0x00025324) calls a row that is not zero."""
    a = site + flow.insns[site].size
    for _ in range(MAX_CALL_AFTER):
        insn = flow.insns.get(a)
        if insn is None:
            return False
        if (insn.mnemonic in ("call", "jmp") and insn.operands and insn.operands[0].type == OP_REG
                and insn.reg_name(insn.operands[0].reg) == register):
            return True
        conditional = insn.mnemonic.startswith("j") and insn.mnemonic != "jmp"
        if (_is_branch(insn) and not conditional) or tables.writes_register(insn, register):
            return False
        a += insn.size
    return False


def _call_tables(flow):
    """(site, table) of each call table in `flow`: `call dword ptr [index*4 + table]`, and `mov reg, dword ptr
    [index*4 + table]` whose register is called next. `jmp dword ptr [index*4 + table]` is a table jump
    (flow.switches)."""
    out = []
    for a in flow.order:
        insn = flow.insns[a]
        mem = tables.indexed_operand(insn)
        if mem is None:
            continue
        ops = insn.operands
        if insn.mnemonic == "call":
            out.append((a, mem.disp & 0xFFFFFFFF))
        elif (insn.mnemonic == "mov" and ops[0].type == OP_REG and ops[0].size == 4
                and _register_called_after(flow, a, insn.reg_name(ops[0].reg))):
            out.append((a, mem.disp & 0xFFFFFFFF))
    return out


def _run_rows(image, table, stops):
    """(row's address, value) of a call table with no bound: from its address while the rows are code addresses or
    a single zero (an empty state's slot), up to the start of another table (`stops`) or two zeros, which end it."""
    rows = []
    site = table
    try:
        while len(rows) < tables.MAX_UNBOUNDED_ROWS and (site == table or site not in stops):
            value = image.dword(site)
            if (value != 0 and not is_code_address(image, value)) or (value == 0 and rows and rows[-1][1] == 0):
                break
            rows.append((site, value))
            site += 4
    except ValueError:   # the run ran off its section
        pass
    while rows and rows[-1][1] == 0:
        rows.pop()
    return rows


def _check_call_tables(translation, vtables, report):
    """Lists every call table and requires each code address among its rows to reach code; returns the summary."""
    image = translation.image
    sites = [(entry, site, table) for entry, flow in sorted(translation.flows.items())
             for site, table in _call_tables(flow)]
    # Where a run with no bound stops: another call table, a table jump's rows, or a vtable.
    stops = {table for _, _, table in sites} | set(vtables.values())
    for flow in translation.flows.values():
        for sw in flow.switches.values():
            stops.update(range(sw.start, sw.end, 4))
    bounded = unbounded = count = 0
    preds = {}
    for entry, site, table in sites:
        flow = translation.flows[entry]
        if entry not in preds:
            preds[entry] = fl.predecessors(flow)
        bound = tables.find_bound(flow, site, image, lambda a, p=preds[entry]: p.get(a, ()))
        rows = None
        if bound is not None:
            try:
                rows = [(table + 4 * k, image.dword(table + 4 * k)) for k in bound.indices]
            except ValueError:   # a row in no section
                rows = None
            if rows is not None and not bound.masked and any(v and not is_code_address(image, v) for _, v in rows):
                rows = None      # the check bounds another value than the index, as a table jump's may (tables.py)
        if rows is None:
            how = "unbounded"
            rows = _run_rows(image, table, stops)
            unbounded += 1
        else:
            how = bound.how
            bounded += 1
        count += len(rows)
        report.lines.append(f"call table 0x{site:08X} in 0x{entry:08X}: {len(rows)} rows at 0x{table:08X}, {how}")
        for row, value in rows:
            if value and is_code_address(image, value) and not reaches_code(translation, value):
                report.missing.append((value, f"row 0x{row:08X} of the call table at 0x{site:08X}, with no "
                                              f"translation"))
    return f"{len(sites)} call tables ({bounded} bounded, {unbounded} unbounded), {count} rows"


def _absolute_operand(insn):
    """The address of `insn`'s memory operand `[address]` (no register, no segment), or None."""
    for op in insn.operands:
        if op.type == OP_MEM and op.mem.base == 0 and op.mem.index == 0 and op.mem.segment == 0:
            return op.mem.disp & 0xFFFFFFFF
    return None


def _check_function_pointers(translation, report):
    """Lists every function pointer the code calls through and requires each code address it can hold (its initial
    value, an immediate stored there) to reach code; returns the summary."""
    image = translation.image
    called = collections.defaultdict(list)   # variable -> the sites that call or jump through it
    stores = collections.defaultdict(list)   # variable -> (site, value) of each `mov dword ptr [variable], imm32`
    for entry, flow in sorted(translation.flows.items()):
        for a in flow.order:
            insn = flow.insns[a]
            address = _absolute_operand(insn)
            if address is None:
                continue
            if (insn.mnemonic in ("call", "jmp") and section_named(image, address, DATA_SECTIONS)
                    and not THUNK_TABLE <= address < THUNK_TABLE + 4 * THUNK_COUNT):
                called[address].append(a)
            elif (insn.mnemonic == "mov" and insn.operands[0].type == OP_MEM and insn.operands[0].size == 4
                    and insn.operands[1].type == OP_IMM):
                stores[address].append((a, insn.operands[1].imm & 0xFFFFFFFF))
    values = 0
    for variable, sites in sorted(called.items()):
        initial = image.dword(variable)
        known = [(None, initial)] if initial else []
        known += [(at, v) for at, v in stores.get(variable, ()) if v]
        distinct = len({v for _, v in known})
        values += distinct
        report.lines.append(f"function pointer 0x{variable:08X} called at "
                            + ", ".join(f"0x{s:08X}" for s in sites) + f": {distinct} values")
        for at, value in known:
            if not is_code_address(image, value) or reaches_code(translation, value):
                continue
            where = (f"stored into the function pointer 0x{variable:08X} at 0x{at:08X}" if at is not None else
                     f"the initial value of the function pointer 0x{variable:08X}")
            report.missing.append((value, f"{where} (called at 0x{sites[0]:08X}), with no translation"))
    return f"{len(called)} function pointers, {values} values"


def _kernel_names(translation):
    """{thunk slot's address: the kernel export's name}, from symbols/kernel_imports.csv; empty for the fixtures."""
    directory = getattr(translation.program, "symbols_dir", None)
    path = Path(directory) / "kernel_imports.csv" if directory else None
    if path is None or not path.exists():
        return {}
    return {int(row["thunk_address"], 16): row["name"]
            for row in csv.DictReader(path.read_text(encoding="utf-8").splitlines())}


def _callee(translation, insn, kernel):
    """The name of the function `insn` calls: a direct call's target's, or a kernel export's through its thunk."""
    op = insn.operands[0] if insn.operands else None
    if op is not None and op.type == OP_IMM:
        fn = translation.program.functions.get(op.imm & 0xFFFFFFFF)
        return fn.name if fn is not None else None
    address = _absolute_operand(insn)
    return kernel.get(address) if address is not None else None


def _routine_immediates(flow, site, ends, positions):
    """The immediates handed as routines to the call at `site`, from the instructions before it since control last
    arrived from elsewhere (a label, or a jump, call or return before it): with `positions`, each `push imm32` that
    pushes an argument at one of them (the nearest push is argument 0); without, each `mov dword ptr [mem], imm32`,
    which fills the record the call takes."""
    out = []
    a = site
    pushes = 0
    for _ in range(MAX_BLOCK):
        if a in flow.labels or a not in ends:
            break
        a = ends[a]
        insn = flow.insns[a]
        if _is_branch(insn):
            break
        ops = insn.operands
        if insn.mnemonic == "push":
            if positions and pushes in positions and ops and ops[0].type == OP_IMM:
                out.append(ops[0].imm & 0xFFFFFFFF)
            pushes += 1
        elif (not positions and insn.mnemonic == "mov" and len(ops) == 2 and ops[0].type == OP_MEM
                and ops[0].size == 4 and ops[1].type == OP_IMM):
            out.append(ops[1].imm & 0xFFFFFFFF)
    return out


def _check_registered_routines(translation, report):
    """Lists every routine handed to a REGISTRARS function and requires it to reach code; returns the summary."""
    image = translation.image
    kernel = _kernel_names(translation)
    count = 0
    for entry, flow in sorted(translation.flows.items()):
        ends = {a + flow.insns[a].size: a for a in flow.order}   # each address -> the instruction that ends there
        for site in flow.order:
            insn = flow.insns[site]
            name = _callee(translation, insn, kernel) if insn.mnemonic == "call" else None
            if name not in REGISTRARS:
                continue
            for value in _routine_immediates(flow, site, ends, REGISTRARS[name]):
                if not is_code_address(image, value):
                    continue
                count += 1
                kind = ("entry" if value in translation.flows else
                        "host function" if reaches_code(translation, value) else "no translation")
                report.lines.append(f"routine 0x{value:08X} passed to {name} at 0x{site:08X}: {kind}")
                if kind == "no translation":
                    report.missing.append((value, f"the routine passed to {name} at 0x{site:08X}, with no "
                                                  f"translation"))
    return f"{count} routines passed to registrars"
