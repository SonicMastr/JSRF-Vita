"""Jump tables: the rows a `jmp dword ptr [index*4 + table]` can select (spec M13-D7;
docs/superpowers/notes/2026-10-18-recomp-table-coverage.md).

MSVC compiles a dense switch to a bound check and a jump through a table of case addresses, and a sparse one through
a byte table first:

    cmp eax, 9 ; ja default ; jmp [eax*4 + table]                    rows 0-9  (JA and JBE: n + 1 rows)
    cmp eax, 9 ; jae default ; jmp [eax*4 + table]                   rows 0-8  (JAE and JB: n rows)
    cmp eax, 9 ; jbe L ; ... L: jmp [eax*4 + table]                  rows 0-9  (the JBE taken to the jump)
    cmp eax, 8 ; ja default ; movzx ecx, byte ptr [eax + bytes] ; jmp [ecx*4 + table]   rows: bytes[0..8]

and may hold the bound in a register (`mov ebx, 0x2c ; cmp eax, ebx ; ja` at 0x00026780). The CRT's hand-written
memmove (0x0017CEC0) adds a mask and negative indices, rows before the table's address:

    and edx, 3 ; ... jmp [edx*4 + table]                             rows 0-3
    cmp ecx, 8 ; jb L ; ... L: neg ecx ; jmp [ecx*4 + table]         rows 0, -1 .. -7
    sub ecx, 4 ; jb L ; ... L: jmp [ecx*4 + table]                   rows -4 .. -1 (what SUB leaves when it borrows)

A bound holds only when every path to the jump runs through a check: find_bound searches back from the jump over each
predecessor, and a merge's rows are the union of its paths' (memmove reaches 0x0017CF1C from four checks, and
0x0012786B jumps straight to 0x0012790A's JA, past its CMP, from a CMP of its own). A path that reaches no check, or
that runs through a call or anything else that changes the index, leaves the jump unbounded.

A table jump with no bound is read by its evidence instead. The game's state dispatches have none (`mov eax,
[ecx+0x60] ; jmp [eax*4 + 0x0021FF88]` at 0x00100770): they index a table by an object's state. Their rows are read
from the table's start while the export marks them (calls.csv `data` rows, which it writes only where Ghidra has an
instruction), or while they are zero or a known function's start. Whatever the table holds at run time, the
translation reads the row from guest memory as the original does, and a row that is no case of the translation goes
through the dispatch table (emit.py), so a row missed here costs a lookup, not the run.
"""
import capstone
from capstone import x86

import semantics as sem
from image import is_code_address

OP_REG, OP_IMM, OP_MEM = x86.X86_OP_REG, x86.X86_OP_IMM, x86.X86_OP_MEM

MAX_ROWS = 1024             # a bound past this is no jump table's (the game's largest has 0x2C + 1 = 45 rows)
MAX_UNBOUNDED_ROWS = 256    # rows read from a table with no bound check
MAX_STEPS = 48              # instructions searched back on one path (memmove: 0x0017CFFF to 0x0017CEFE, about 40)
NEAR = 0x10000              # an unmarked, unbounded table's rows are code within this many bytes of the function

# Each register name -> the 32-bit register it is part of.
FULL_REGISTER = {}
for _full in ("eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"):
    FULL_REGISTER[_full] = _full
    FULL_REGISTER[_full[1:]] = _full
for _full, _low, _high in (("eax", "al", "ah"), ("ecx", "cl", "ch"), ("edx", "dl", "dh"), ("ebx", "bl", "bh")):
    FULL_REGISTER[_low] = FULL_REGISTER[_high] = _full


class Bound:
    """The rows the checks on every path to a table jump let it select: their indices in ascending order (negative:
    before the table's address), and how they were bounded, for the manifest. `masked` is true when a mask (AND)
    bounds them, which may let through rows the code never selects."""

    def __init__(self, indices, how, masked=False):
        self.indices, self.how, self.masked = indices, how, masked


def is_register(insn, op, full):
    """True when operand `op` of `insn` is the 32-bit register `full` itself."""
    return op.type == OP_REG and insn.reg_name(op.reg) == full


def writes_register(insn, full):
    """True when `insn` may change the 32-bit register `full` or a part of it. A call may change any: its callee's
    convention is not known here."""
    if insn.mnemonic == "call":
        return True
    try:
        _, written = insn.regs_access()
    except capstone.CsError:
        return True
    return any(FULL_REGISTER.get(insn.reg_name(r)) == full for r in written)


def branch_target(insn):
    op = insn.operands[0] if insn.operands else None
    return op.imm & 0xFFFFFFFF if op is not None and op.type == OP_IMM else None


def indexed_operand(insn):
    """The memory operand `[index*4 + table]` of `insn` (no base register, no segment), or None: a table jump's, a
    call table's (`call dword ptr [index*4 + table]`), or a row's load (`mov reg, dword ptr [index*4 + table]`)."""
    for op in insn.operands:
        if (op.type == OP_MEM and op.mem.base == 0 and op.mem.index != 0 and op.mem.scale == 4
                and op.mem.segment == 0):
            return op.mem
    return None


def find_bound(flow, site, image, preds_of):
    """The Bound of the table jump, call or row load at `site` (its operand `[index*4 + table]`), or None.
    `preds_of(address)` gives the instructions that pass control to an address: flow.build asks first during its walk,
    with the edges it has decoded so far, for the rows to follow, and again once the function is decoded, with all of
    them, for the bound that holds. The coverage guard asks for a call table's (coverage.py)."""
    insn = flow.insns[site]
    index = insn.reg_name(indexed_operand(insn).index)
    if FULL_REGISTER.get(index) != index:
        return None
    return _bound_before(flow, site, index, None, image, preds_of, ())


def _union(bounds):
    if not bounds or any(b is None for b in bounds):
        return None
    indices = sorted(set().union(*(b.indices for b in bounds)))
    how = " | ".join(dict.fromkeys(b.how for b in bounds))
    return Bound(indices, how, any(b.masked for b in bounds))


def _bound_before(flow, at, index, transform, image, preds_of, path):
    """The Bound on `index` where control reaches `at`, over every predecessor. `transform` is what changes the index
    between there and the jump: a byte table's MOVZX or a NEG, at most one. `path` holds the addresses searched so far,
    so that a loop back without a check ends the search."""
    sources = preds_of(at)
    if not sources or at in path or len(path) >= MAX_STEPS:
        return None
    path = path + (at,)
    return _union([_bound_from(flow, p, at, index, transform, image, preds_of, path) for p in sorted(sources)])


def _bound_from(flow, p, at, index, transform, image, preds_of, path):
    """The Bound on `index` on the edge from the instruction at `p` to `at`."""
    insn = flow.insns[p]
    m, ops = insn.mnemonic, insn.operands
    taken = m.startswith("j") and branch_target(insn) == at
    if (m in ("ja", "jae") and not taken) or (m in ("jb", "jbe") and taken):
        # Falling through JA or JAE, or taking JB or JBE: the index is at most (or below) what the flags compared,
        # when they compared the index. A branch on another value (memmove's `cmp ecx, 8 ; jb` on the way to a jump
        # indexed by EDX) says nothing of it, and the search goes on past it, as past any instruction that leaves the
        # index alone.
        bound = _bound_by_flags(flow, p, m, index, transform, image, preds_of, path)
        if bound is not None:
            return bound
    if not writes_register(insn, index):
        return _bound_before(flow, p, index, transform, image, preds_of, path)
    text = f"{m} {insn.op_str}"
    if transform is None and m == "neg" and is_register(insn, ops[0], index):
        return _bound_before(flow, p, index, ("neg", text), image, preds_of, path)
    if (transform is None and m == "movzx" and ops[1].type == OP_MEM and ops[1].size == 1 and ops[1].mem.base != 0
            and ops[1].mem.index == 0 and ops[1].mem.segment == 0):
        source = insn.reg_name(ops[1].mem.base)
        if FULL_REGISTER.get(source) != source:
            return None
        return _bound_before(flow, p, source, ("bytes", text, ops[1].mem.disp & 0xFFFFFFFF), image, preds_of, path)
    if m == "and" and is_register(insn, ops[0], index):
        # A mask: an immediate, or a register that holds a constant (memmove's `mov edx, 3 ... and edx, ecx` at
        # 0x0017CF30 leaves edx at most 3).
        if ops[1].type == OP_IMM:
            mask = ops[1].imm & 0xFFFFFFFF
        elif ops[1].type == OP_REG:
            known = {}   # register -> the constant it holds before the AND
            for register in (index, insn.reg_name(ops[1].reg)):
                if FULL_REGISTER.get(register) == register:
                    value = _register_constant(flow, p, register, preds_of, path)
                    if value is not None:
                        known[register] = value
            if not known:
                return None
            register = min(known, key=known.get)
            mask = known[register]
            text += f" ({register} = {mask})"
        else:
            return None
        if mask >= MAX_ROWS:
            return None
        return _transformed([k for k in range(mask + 1) if k & ~mask == 0], text, transform, image, masked=True)
    constant = _constant_of(insn, index)
    if constant is not None and constant < MAX_ROWS:
        return _transformed([constant], text, transform, image)
    return None


def _constant_of(insn, register):
    """The constant `insn` sets `register` to (MOV reg, imm; XOR reg, reg), or None."""
    ops = insn.operands
    if insn.mnemonic == "mov" and is_register(insn, ops[0], register) and ops[1].type == OP_IMM:
        return ops[1].imm & 0xFFFFFFFF
    if insn.mnemonic in ("xor", "sub") and is_register(insn, ops[0], register) and is_register(insn, ops[1], register):
        return 0
    return None


def _bound_by_flags(flow, branch_at, branch, index, transform, image, preds_of, path):
    """The Bound a JA/JAE (fallen through) or JB/JBE (taken) at `branch_at` sets on `index`, from the instruction
    that last set the flags on each path before it."""
    def search(at, path):
        sources = preds_of(at)
        if not sources or at in path or len(path) >= MAX_STEPS:
            return None
        path = path + (at,)
        found = []
        for p in sorted(sources):
            insn = flow.insns[p]
            if sem.flag_effects(insn, True)[1]:
                found.append(_bound_by_check(flow, p, branch, index, transform, image, preds_of, path))
            elif writes_register(insn, index):
                return None
            else:
                found.append(search(p, path))
        return _union(found)
    return search(branch_at, path)


def _bound_by_check(flow, at, branch, index, transform, image, preds_of, path):
    """The Bound from the flag-setting instruction at `at`: CMP of the index with a constant or a register that holds
    one, or, for JB, a SUB of a constant (it borrows when the index was below it, and leaves -n .. -1)."""
    check = flow.insns[at]
    ops = check.operands
    if len(ops) != 2 or not is_register(check, ops[0], index):
        return None
    how = f"{check.mnemonic} {check.op_str}"
    if check.mnemonic == "cmp":
        if ops[1].type == OP_IMM:
            n = ops[1].imm & 0xFFFFFFFF
        elif ops[1].type == OP_REG and FULL_REGISTER.get(check.reg_name(ops[1].reg)) == check.reg_name(ops[1].reg):
            n = _register_constant(flow, at, check.reg_name(ops[1].reg), preds_of, path)
            if n is None:
                return None
            how += f" = {n}"
        else:
            return None
        count = n + 1 if branch in ("ja", "jbe") else n
        if not 0 < count <= MAX_ROWS:
            return None
        indices = list(range(count))
    elif check.mnemonic == "sub" and branch == "jb" and ops[1].type == OP_IMM:
        n = ops[1].imm & 0xFFFFFFFF
        if not 0 < n <= MAX_ROWS:
            return None
        indices = list(range(-n, 0))
    else:
        return None
    return _transformed(indices, f"{how}; {branch}", transform, image)


def _register_constant(flow, at, register, preds_of, path):
    """The largest constant `register` holds where control reaches `at`, over every path (MOV reg, imm or XOR reg, reg
    sets it last on each), or None."""
    sources = preds_of(at)
    if not sources or at in path or len(path) >= MAX_STEPS:
        return None
    path = path + (at,)
    values = []
    for p in sorted(sources):
        insn = flow.insns[p]
        if writes_register(insn, register):
            value = _constant_of(insn, register)
        else:
            value = _register_constant(flow, p, register, preds_of, path)
        if value is None:
            return None
        values.append(value)
    return max(values)


def _transformed(indices, how, transform, image, masked=False):
    """The Bound of `indices` after `transform`: a byte table maps each to its byte, NEG negates each."""
    if transform is not None and transform[0] == "bytes":
        if indices[0] < 0:
            return None
        indices = sorted({image.read(transform[2] + k, 1)[0] for k in indices})
    elif transform is not None:
        indices = sorted(-k for k in indices)
    return Bound(indices, how if transform is None else f"{how}; {transform[1]}", masked)


def unbounded_rows(table, entry, image, program, entries, decoder):
    """(index, row) of a table jump with no bound check, from the table's start: while the export marks the row, or it
    is zero or a known function's start, trailing zeros dropped. A table none of whose first rows qualifies is read
    while its rows are code near the function that decodes (the CRT's memmove's tails, at 0x0017CFFF)."""
    rows = []
    site = table
    try:
        while len(rows) < MAX_UNBOUNDED_ROWS:
            row = image.dword(site)
            if not (site in program.table_entries or row == 0 or row in entries):
                break
            rows.append(row)
            site += 4
        while rows and rows[-1] == 0:
            rows.pop()
        if not rows:
            site = table
            while len(rows) < MAX_UNBOUNDED_ROWS:
                row = image.dword(site)
                if not (entry <= row < entry + NEAR and is_code_address(image, row)) or decoder.at(row) is None:
                    break
                rows.append(row)
                site += 4
    except ValueError:   # the table ran off its section
        pass
    return list(enumerate(rows))
