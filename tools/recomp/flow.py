"""One function's control flow, and the analyses its translation needs (spec M13-D4, D5, D7).

A function is decoded by recursive descent from its entry: fall-through, conditional and unconditional jumps, and the
entries of its switch tables. A jump to another function's entry is a tail call, and so is falling into one. Calls
are not followed; each callee is a function of its own.
"""
import capstone
from capstone import x86

import semantics as sem
import tables
from image import is_code_address

OP_REG, OP_IMM, OP_MEM = x86.X86_OP_REG, x86.X86_OP_IMM, x86.X86_OP_MEM

_md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
_md.detail = True


class Decoder:
    """Instructions by address, decoded once."""

    def __init__(self, image):
        self.image = image
        self.cache = {}

    def at(self, address):
        insn = self.cache.get(address)
        if insn is None:
            code = self.image.read(address, 16)
            insn = next(_md.disasm(code, address), None)
            self.cache[address] = insn
        return insn


class TranslationError(Exception):
    pass


# CRT helpers whose argument is ST0, which they pop (spec M11-D6's mapped helpers): _ftol (0x0017C3E8) truncates it
# to EDX:EAX. Calls to them are translated inline, so they take no part in the x87 stack's call rule.
FTOL = 0x0017C3E8
X87_ARGUMENT_CALLS = {FTOL}


class Switch:
    """`jmp [table + index*4]` (tables.py): the table's address; its rows as (index, value), the index negative for a
    row before the table's address; how they were bounded ("unbounded" when no check dominates the jump); the rows
    that are labels of this function (`targets`), those that are other functions' entries or lie outside this one
    (`outside`, tail calls), whether a row is zero, and the rows that are not code. [start, end) spans the rows."""

    def __init__(self, table, rows, bound, bounded, targets, outside, zero, not_code):
        self.table, self.rows, self.bound, self.bounded = table, rows, bound, bounded
        self.targets, self.outside, self.zero, self.not_code = targets, outside, zero, not_code
        indices = [k for k, _ in rows] or [0]
        self.start = table + 4 * min(min(indices), 0)
        self.end = table + 4 * (max(indices) + 1) if rows else table


class Flow:
    def __init__(self, entry):
        self.entry = entry
        self.insns = {}          # address -> capstone instruction
        self.labels = set()      # addresses some jump lands on
        self.switches = {}       # address of the jmp -> Switch
        self.tail_calls = {}     # address -> target (a jmp or fall-through into another function's entry)
        self.order = []          # instruction addresses, ascending
        self.flags_live_after = {}   # address -> frozenset of flags read later (before redefinition)
        self.x87_depth = {}      # address -> stack depth before the instruction (None: dynamic, see x87_static)
        self.x87_static = True
        self.returns_float = 0   # x87 depth at RET (0 or 1)
        self.flags_in = frozenset()
        self.x87_reason = None   # why the x87 depths did not resolve (the dynamic fallback)   # flags read at entry, which the caller passes in c.eflags
        self.ret_pop = None      # the n of RET n (None: no RET)
        # address -> the instructions the walk has seen pass control to it so far, for a table jump's bound check
        # while the walk still runs (tables.py); predecessors() gives them all once it is done.
        self.walk_preds = {}


def is_terminator(insn):
    m = insn.mnemonic
    return m in ("ret", "retn", "jmp", "hlt", "int3", "ud2", "iretd") or m.startswith("ljmp")


def jump_target(insn):
    op = insn.operands[0] if insn.operands else None
    if op is not None and op.type == OP_IMM:
        return op.imm & 0xFFFFFFFF
    return None


def build(entry, decoder, program, stop_at=None, extent=None):
    """Recursive descent from `entry`. `stop_at` (the set of all function entries) ends a path at another entry.
    `extent`, the function's [start, end) when its size is known, tells a jump table's row that is a case of this
    function from one outside it, which is a tail call (tables.py)."""
    entries = stop_at if stop_at is not None else program.entries()
    flow = Flow(entry)
    work = [entry]
    seen = set()
    tables_of = TableReader(decoder, program, entry, entries, extent)
    while True:
        _walk(flow, work, seen, decoder, entries, tables_of)
        flow.order = sorted(flow.insns)
        if not _settle_tables(flow, work, tables_of):
            break
    for a in flow.order:
        insn = flow.insns[a]
        if insn.mnemonic in ("ret", "retn"):
            n = insn.operands[0].imm if insn.operands else 0
            if flow.ret_pop is not None and flow.ret_pop != n:
                raise TranslationError(f"0x{entry:08X}: RET {flow.ret_pop} and RET {n}")
            flow.ret_pop = n
    return flow


def _walk(flow, work, seen, decoder, entries, tables_of):
    """Decodes from each address in `work` until every path ends: in a return, a jump out, a tail call, or code
    already decoded. Records each edge in flow.walk_preds."""
    entry = flow.entry
    while work:
        a = work.pop()
        while True:
            if a in seen:
                break
            if a != entry and a in entries:
                # Falling through (or jumping) into another function: a tail call.
                break
            insn = decoder.at(a)
            if insn is None:
                raise TranslationError(f"0x{a:08X}: undecodable bytes in the function at 0x{entry:08X}")
            seen.add(a)
            flow.insns[a] = insn
            m = insn.mnemonic
            nxt = a + insn.size
            if m.startswith("j") and m != "jmp":   # jcc, jecxz, jcxz
                t = jump_target(insn)
                _branch(flow, entry, entries, a, t, work)
                if nxt in entries and nxt != entry:
                    flow.tail_calls[nxt] = nxt
                flow.walk_preds.setdefault(nxt, set()).add(a)
                a = nxt
                continue
            if m in ("loop", "loope", "loopne"):
                _branch(flow, entry, entries, a, jump_target(insn), work)
                flow.walk_preds.setdefault(nxt, set()).add(a)
                a = nxt
                continue
            if m == "jmp":
                t = jump_target(insn)
                if t is not None:
                    _branch(flow, entry, entries, a, t, work)
                else:
                    sw = tables_of.switch(flow, a, lambda x: flow.walk_preds.get(x, ()))
                    if sw is not None:
                        flow.switches[a] = sw
                        _follow_cases(flow, a, sw.targets, work)
                break
            if is_terminator(insn):
                break
            if nxt in entries and nxt != entry:
                flow.tail_calls[a] = nxt   # falls through into the next function
                break
            flow.walk_preds.setdefault(nxt, set()).add(a)
            a = nxt


def _branch(flow, entry, entries, at, target, work):
    if target is None:
        raise TranslationError(f"0x{at:08X}: branch with no immediate target")
    if target != entry and target in entries:
        flow.tail_calls[at] = target
        return
    flow.labels.add(target)
    flow.walk_preds.setdefault(target, set()).add(at)
    work.append(target)


def _follow_cases(flow, site, targets, work):
    for t in targets:
        flow.labels.add(t)
        flow.walk_preds.setdefault(t, set()).add(site)
        work.append(t)


class TableReader:
    """Reads one function's table jumps (tables.py): the rows, and which are labels of this function, tail calls
    (another function's entry, or code outside this function's extent), zero, or not code."""

    def __init__(self, decoder, program, entry, entries, extent):
        self.decoder, self.image, self.program = decoder, decoder.image, program
        self.entry, self.entries, self.extent = entry, entries, extent

    def switch(self, flow, site, preds_of):
        """The Switch of `jmp dword ptr [index*4 + table]` at `site`, bounded over the predecessors `preds_of` gives;
        None for any other indirect jump."""
        insn = flow.insns[site]
        if not insn.operands or insn.operands[0].type != OP_MEM:
            return None
        mem = insn.operands[0].mem
        if mem.base != 0 or mem.index == 0 or mem.scale != 4 or mem.segment != 0:
            return None
        table = mem.disp & 0xFFFFFFFF
        bound = tables.find_bound(flow, site, self.image, preds_of)
        how, rows = "unbounded", None
        if bound is not None:
            rows = self.read_rows(table, bound.indices)
            if rows is None or (not bound.masked and any(v and not is_code_address(self.image, v) for _, v in rows)):
                # A compare's rows are all code; one that is not means the check bounds another value than the
                # table's index (0x001958D9's byte table is indexed from a base lowered by the index's minimum).
                how, bound, rows = f"unbounded ({bound.how} gives rows that are not code)", None, None
        if bound is None:
            rows = tables.unbounded_rows(table, self.entry, self.image, self.program, self.entries, self.decoder)
        targets, outside, not_code, zero = set(), set(), [], False
        for _, t in rows:
            if t == 0:
                zero = True
            elif not is_code_address(self.image, t):
                not_code.append(t)
            elif t != self.entry and (t in self.entries or
                                      (self.extent is not None and not self.extent[0] <= t < self.extent[1])):
                outside.add(t)
            else:
                targets.add(t)
        return Switch(table, rows, bound.how if bound else how, bound is not None, sorted(targets), sorted(outside),
                      zero, not_code)

    def read_rows(self, table, indices):
        try:
            return [(k, self.image.dword(table + 4 * k)) for k in indices]
        except ValueError:   # a row in no section
            return None


def _settle_tables(flow, work, tables_of):
    """Bounds each table jump again over all its predecessors, now that the walk is done: the walk bounded it over the
    edges it had decoded when it reached it. A bound that grew adds the new rows as cases (into `work`, to decode); a
    path that bypasses every check makes the jump unbounded, and the rows the check gave stay cases. True when there
    is more to decode."""
    if not flow.switches:
        return False
    preds = predecessors(flow)
    for site in sorted(flow.switches):
        old = flow.switches[site]
        new = tables_of.switch(flow, site, lambda x: preds.get(x, ()))
        if not new.bounded:
            if old.bounded:
                old.bounded = False
                old.bound += ", which another path to the jump bypasses"
            continue
        if old.bounded and [k for k, _ in new.rows] == [k for k, _ in old.rows]:
            continue
        # A case the walk already decoded stays one: it is taken only when the live row is its address.
        new.targets = sorted(set(new.targets) | set(old.targets))
        new.outside = sorted(set(new.outside) | set(old.outside))
        flow.switches[site] = new
        _follow_cases(flow, site, [t for t in new.targets if t not in flow.insns], work)
    return bool(work)


def predecessors(flow):
    """Each instruction's predecessors inside the function."""
    preds = {a: set() for a in flow.order}
    for a in flow.order:
        for s in successors(flow, a):
            preds[s].add(a)
    return preds


def successors(flow, a):
    """The instruction addresses control can reach from `a` inside the function."""
    insn = flow.insns[a]
    m = insn.mnemonic
    nxt = a + insn.size
    out = []
    if a in flow.switches:
        return list(flow.switches[a].targets)
    if a in flow.tail_calls:
        if m.startswith("j") and m != "jmp" and nxt in flow.insns:   # jcc to another function: falls through too
            out.append(nxt)
        return out
    if m == "jmp":
        t = jump_target(insn)
        return [t] if t is not None and t in flow.insns else []
    if is_terminator(insn):
        return []
    if (m.startswith("j") or m.startswith("loop")) and m != "jmp":
        t = jump_target(insn)
        if t in flow.insns:
            out.append(t)
    if nxt in flow.insns:
        out.append(nxt)
    return out


def analyse_flags(flow, entry_flags=lambda target: frozenset()):
    """Backward liveness of the flags (spec M13-D4). Flags are dead at returns. A tail call and a call pass on the
    flags their target reads at its entry (`entry_flags`: some functions are entered in the middle of code that set
    them), and a call defines all of them otherwise. flow.flags_in is what the function reads at its entry."""
    preds = {a: [] for a in flow.order}
    for a in flow.order:
        for s in successors(flow, a):
            preds[s].append(a)
    live_in = {a: frozenset() for a in flow.order}
    work = list(reversed(flow.order))
    in_work = set(work)
    while work:
        a = work.pop()
        in_work.discard(a)
        insn = flow.insns[a]
        after = frozenset().union(*(live_in[s] for s in successors(flow, a))) if successors(flow, a) else frozenset()
        if a in flow.tail_calls:
            after = after | entry_flags(flow.tail_calls[a])
        if a in flow.switches:
            for t in flow.switches[a].outside:
                after = after | entry_flags(t)
        immediate = _immediate_nonzero_count(insn)
        reads, writes = sem.flag_effects(insn, immediate)
        if insn.mnemonic == "call":
            t = jump_target(insn)
            reads = entry_flags(t) if t is not None else frozenset()
        if sem.conditional_writer(insn, immediate):
            writes = frozenset()
        before = (after - writes) | reads
        flow.flags_live_after[a] = after
        if before != live_in[a]:
            live_in[a] = before
            for p in preds[a]:
                if p not in in_work:
                    work.append(p)
                    in_work.add(p)
    flow.flags_in = live_in.get(flow.entry, frozenset())


def _immediate_nonzero_count(insn):
    ops = insn.operands
    if insn.mnemonic in sem.SHIFTS | sem.ROTATES and ops:
        last = ops[-1]
        if last.type == OP_IMM:
            return (last.imm & 31) != 0
        if len(ops) == 1:   # a shift by 1 has no count operand
            return True
    return False


def analyse_x87(flow, float_returners, indirect_returns_float):
    """Static x87 stack depths (spec M13-D5). `float_returners` is the set of function entries whose RET leaves a
    value on the stack. `indirect_returns_float(address)` answers the same for an indirect call site, or None when
    unknown. Sets flow.x87_static to False when the depths do not resolve to one number per instruction."""
    flow.x87_static, flow.x87_depth, flow.x87_reason = True, {}, None
    depth_in = {flow.entry: 0}
    work = [flow.entry]
    ret_depths = set()
    ok = True
    while work and ok:
        a = work.pop()
        d = depth_in[a]
        insn = flow.insns[a]
        if sem.is_x87(insn):
            if insn.mnemonic == "fninit":
                d_after = 0
            else:
                if d < sem.x87_reads(insn):
                    ok = False
                    flow.x87_reason = f"0x{a:08X} {insn.mnemonic} reads below the stack (depth {d})"
                    break
                d_after = d + sem.x87_delta(insn)
                if d_after < 0 or d_after > 8:
                    ok = False
                    flow.x87_reason = f"0x{a:08X} {insn.mnemonic} overflows the stack"
                    break
        elif insn.mnemonic == "call" and jump_target(insn) in X87_ARGUMENT_CALLS:
            # A CRT helper that takes its argument in ST0 and pops it (_ftol): translated inline (emit.py).
            if d < 1:
                ok = False
                flow.x87_reason = f"0x{a:08X} _ftol with an empty stack"
                break
            d_after = d - 1
        elif insn.mnemonic == "call":
            if d != 0:
                ok = False
                flow.x87_reason = f"0x{a:08X} call with {d} values on the stack"
                break
            t = jump_target(insn)
            if t is not None:
                d_after = 1 if t in float_returners else 0
            else:
                r = indirect_returns_float(a)
                if r is None:
                    ok = False
                    flow.x87_reason = f"0x{a:08X} indirect call of unknown return"
                    break
                d_after = r
        elif insn.mnemonic in ("ret", "retn"):
            ret_depths.add(d)
            d_after = d
        else:
            d_after = d
        # A table jump whose rows include tail calls, or that has no case (every row goes through the dispatch
        # table), leaves the function. Its default case for a row it was not translated with does too, but only when
        # the game changed the table; with values on the static stack that case stops instead (emit.py).
        leaves_by_table = a in flow.switches and (flow.switches[a].outside or not flow.switches[a].targets)
        if (a in flow.tail_calls or leaves_by_table or
                (insn.mnemonic == "jmp" and jump_target(insn) is None and a not in flow.switches)) and d != 0:
            ok = False   # a tail call leaves with values on the stack
            flow.x87_reason = f"0x{a:08X} tail call with {d} values on the stack"
            break
        flow.x87_depth[a] = d
        for s in successors(flow, a):
            if s in depth_in:
                if depth_in[s] != d_after:
                    ok = False
                    flow.x87_reason = f"0x{s:08X} reached with depths {depth_in[s]} and {d_after}"
                    break
            else:
                depth_in[s] = d_after
                work.append(s)
    if ok and (len(ret_depths) > 1 or (ret_depths and max(ret_depths) > 1)):
        flow.x87_reason = f"returns with depths {sorted(ret_depths)}"
    if not ok or len(ret_depths) > 1 or (ret_depths and max(ret_depths) > 1):
        flow.x87_static = False
        flow.x87_depth = {}
        flow.returns_float = 0
        return
    for a in flow.order:   # instructions no path reached keep no depth: they are dead
        flow.x87_depth.setdefault(a, None)
    flow.returns_float = ret_depths.pop() if ret_depths else 0


def indirect_float_guess(flow, call_address):
    """For an indirect call, whether the code after it reads an x87 value it did not push: then the callee returned
    one in ST0. Looks along the fall-through path to the first x87 instruction."""
    a = call_address
    insn = flow.insns[a]
    a += insn.size
    for _ in range(64):
        insn = flow.insns.get(a)
        if insn is None:
            return 0
        if sem.is_x87(insn):
            if insn.mnemonic in sem.X87_PUSH and sem.x87_reads(insn) == 0:
                return 0
            return 1 if sem.x87_reads(insn) >= 1 else 0
        if insn.mnemonic in ("call", "ret", "retn", "jmp") or insn.mnemonic.startswith("j"):
            return 0
        a += insn.size
    return 0
