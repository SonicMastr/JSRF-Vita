"""Code Ghidra never disassembled (spec M14-D12).

Ghidra's auto-analysis follows calls and jumps, so the only code it misses is code that nothing in its listing branches
to: functions reached through a pointer alone. The CRT's initializer table holds one (0x00181212, which `_rtinit`
calls at boot) and vtables hold others (0x0001FF90 beside 0x0001FF30). The export's discovery (spec M12-D2) walks
Ghidra's instructions, so it cannot see them; a native build, which has no x86 code to fall back on, stops at the first
call of one. The translator finds them here instead, by decoding the XBE with capstone, by rules that mirror the
export's:

- The known code is what the known functions' flows decode (a function with no flow counts by its range). Ghidra's
  ranges are not used for anything else: they can be short of a function's last instructions (0x0007FFB0's ends at
  0x00080004, where a constant in .data happens to point) or long past them (0x00052050's 755 bytes run over the
  function at 0x000521B0, which the game's table at 0x001F9888 calls). The flows' jump tables count as known too. A
  gap is a run of code-section bytes outside them.
- A candidate is a code pointer into a gap: an aligned dword of .rdata or .data, or an immediate operand of a known
  function's instruction (branch targets aside).
- It must start a function by its surroundings. A linear sweep of its gap from the gap's start finds the instruction
  starts; a candidate must be one, and the code before it must end with an instruction that does not fall through
  (RET, JMP) or be the gap's start, alignment padding skipped (90, CC, NOP, INT3, MOV EDI,EDI, LEA r,[r]). The gap's
  start qualifies because the known instruction before it cannot fall into it: a flow follows its fall-through.
  Data in a gap can throw the sweep off (0x000B6754's dwords decode as a SUB that eats the first NOP of the padding
  before 0x000B6760), so a 16-aligned candidate right after a padding byte qualifies too: MSVC aligns functions to 16
  with that padding (the export takes 16-aligned pointer targets alone, M12-D2).
- Its body (recursive descent, flow.build) must decode and stay inside its gap. A jump into known code is not a
  function of its own; a jump to a function start in another gap, or a JMP back before its own entry, is a tail call,
  and its target a candidate too.
- Candidates are taken in address order; one inside an earlier one's body is inner code and is dropped. A found
  function's own immediates are candidates too, until nothing new turns up, and so are its calls' targets, since
  Ghidra never saw those calls (0x00080688 calls 0x0006F890). A call's target is a function start by being called, so
  it needs neither the boundary nor to be outside an earlier body.
- A known start can be wrong. Ghidra made FUN_00100000 from the constant in `test eax, 0x100000` (0x0001350E), and
  it lies inside the MOVZX at 0x000FFFFF of the real function 0x000FFFD0, which a vtable row (0x001D1CBC) points
  at; 0x000FFFD0's body then ran into FUN_00100000's code at the gap's end and was refused. A candidate whose
  instruction runs over the known start at its gap's end claims that start's code: the gap is taken again without
  it, and the candidate is a function when its body fits there (the translator then demotes the start it lies in,
  recomp.py demote_overlapped_starts).
"""
import bisect

from capstone import x86

import flow as fl
from image import CODE_SECTIONS, DATA_SECTIONS

PADDING_BYTES = (0x90, 0xCC)


class Found:
    """A function the translator found: [entry, entry + size), its origin, and the first reference to it."""

    def __init__(self, entry, size, origin, section, evidence):
        self.entry, self.size, self.origin, self.section, self.evidence = entry, size, origin, section, evidence
        self.body = set()


def is_padding(insn):
    """MSVC's alignment filler: NOP, INT3, MOV EDI,EDI, or LEA of a register to itself with no displacement."""
    m = insn.mnemonic
    if m in ("nop", "int3"):
        return True
    if m == "mov" and insn.op_str == "edi, edi":
        return True
    if m == "lea" and len(insn.operands) == 2:
        dst, src = insn.operands
        return (dst.type == x86.X86_OP_REG and src.type == x86.X86_OP_MEM and src.mem.base == dst.reg
                and src.mem.index == 0 and src.mem.disp == 0)
    return False


def merge(spans):
    """Sorted, disjoint [start, end) intervals covering `spans`."""
    out = []
    for start, end in sorted(spans):
        if out and start <= out[-1][1]:
            out[-1][1] = max(out[-1][1], end)
        else:
            out.append([start, end])
    return out


class Gaps:
    """The code-section bytes outside the known code, each run with its instruction starts. A known start in
    `ignored` (one a found function claimed) counts for nothing: its code is left out of `known_code` by the caller,
    and its range is not known either."""

    def __init__(self, image, program, decoder, known_code, known_data, ignored=frozenset()):
        self.image, self.decoder = image, decoder
        spans = [(a, a + decoder.at(a).size) for a in known_code] + list(known_data)
        spans += [(f.address, f.address + f.size) for f in program.functions.values()
                  if f.size > 0 and f.address not in known_code and f.address not in ignored]
        covered = merge(spans)
        self.cover_starts = [s for s, _ in covered]
        self.cover_ends = [e for _, e in covered]
        # The functions by start, for the origin of the code after one.
        self.function_starts = sorted((f.address, f.origin) for f in program.functions.values())
        self.sections = [(vaddr, vaddr + vsize, name) for vaddr, vsize, raw, rawsize, name in image.sections
                         if name in CODE_SECTIONS]
        self.swept = {}   # gap start -> {instruction start: begins a function by its surroundings}

    def section_of(self, v):
        for lo, hi, name in self.sections:
            if lo <= v < hi:
                return lo, hi, name
        return None

    def gap_of(self, v):
        """[lo, hi) of the gap that holds v, or None when v is known code or in no code section."""
        s = self.section_of(v)
        if s is None:
            return None
        i = bisect.bisect_right(self.cover_starts, v)
        if i > 0 and self.cover_ends[i - 1] > v:
            return None
        lo = max(s[0], self.cover_ends[i - 1] if i > 0 else s[0])
        hi = min(s[1], self.cover_starts[i] if i < len(self.cover_starts) else s[1])
        return lo, hi

    def origin_before(self, v):
        i = bisect.bisect_right(self.function_starts, (v, "~")) - 1
        return self.function_starts[i][1] if i >= 0 else "game"

    def starts(self, lo, hi):
        """Linear sweep of [lo, hi): each instruction start, with whether it begins a function by its surroundings."""
        if lo in self.swept:
            return self.swept[lo]
        out = {}
        a, after_break = lo, True
        while a < hi:
            if self.image.read(a, 1)[0] in PADDING_BYTES:
                a += 1
                continue
            insn = self.decoder.at(a)
            if insn is None or a + insn.size > hi:
                after_break = False
                a += 1
                continue
            if is_padding(insn):
                a += insn.size
                continue
            out[a] = after_break
            after_break = fl.is_terminator(insn)
            a += insn.size
        self.swept[lo] = out
        return out

    def at_boundary(self, v, lo, hi):
        """True when v starts a function by its surroundings (the rules above)."""
        if self.starts(lo, hi).get(v, False):
            return True
        return v % 16 == 0 and v > lo and self.image.read(v - 1, 1)[0] in PADDING_BYTES


def data_pointers(image, gaps):
    """(site, value) for every aligned dword of .rdata and .data that points into a gap."""
    out = []
    for vaddr, vsize, raw, rawsize, name in image.sections:
        if name not in DATA_SECTIONS:
            continue
        start = (vaddr + 3) & ~3
        size = min(vsize, rawsize) - (start - vaddr)
        if size < 4:
            continue
        data = image.read(start, size)
        for off in range(0, size - 3, 4):
            v = int.from_bytes(data[off:off + 4], "little")
            if gaps.gap_of(v) is not None:
                out.append((start + off, v))
    return out


def call_targets(flow):
    """(site, target) of a flow's direct calls."""
    return [(a, fl.jump_target(insn)) for a, insn in flow.insns.items()
            if insn.mnemonic == "call" and fl.jump_target(insn) is not None]


def immediates(flow):
    """(site, value) for the immediate operands of a flow's instructions, its branch targets left out: a jump stays
    inside its function, and a call's target is code Ghidra followed."""
    out = []
    for a, insn in flow.insns.items():
        if insn.mnemonic.startswith("j") or insn.mnemonic in ("call", "loop", "loope", "loopne"):
            continue
        for op in insn.operands:
            if op.type == x86.X86_OP_IMM:
                out.append((a, op.imm & 0xFFFFFFFF))
    return out


def tail_exits(body, lo, hi, entries):
    """(site, target) of each branch inside [lo, hi) that leaves it for an address that is not a function's entry, and
    of each JMP back before the body's entry (MSVC lays a function out from its entry up, so that is a tail call: the
    thunk at 0x00082770 ends in a JMP to 0x00081860); None when the body falls out of [lo, hi) instead."""
    exits = []
    for a, insn in body.insns.items():
        if not (lo <= a < hi):
            continue
        if insn.mnemonic.startswith("j"):
            t = fl.jump_target(insn)
            leaves = t is not None and not (lo <= t < hi)
            # A jump that itself lies before the entry is in code the body absorbed through such a tail call; it is
            # judged again once that code is a function of its own.
            back = t is not None and insn.mnemonic == "jmp" and t < body.entry <= a
            if (leaves or back) and t not in entries:
                exits.append((a, t))
        if not fl.is_terminator(insn) and a + insn.size >= hi and a + insn.size not in entries:
            return None
    return sorted(exits)


def discover(image, program, decoder, code_immediates, known_code=frozenset(), known_data=(), code_of=None,
             claimed=None):
    """The functions outside the known code that a pointer reaches, by the rules above: {entry: Found}.
    `known_code` is every instruction address the known functions' flows reach, `known_data` their jump tables'
    [start, end) spans. With `code_of`, the same addresses by known start, a candidate may claim a known start that
    lies inside one of its instructions; `claimed` receives {start: (candidate, its instruction over it)}."""
    if not hasattr(image, "sections"):
        return {}
    if claimed is None:
        claimed = {}
    ignored = set()   # the known starts claimed so far
    gaps = Gaps(image, program, decoder, known_code, known_data)
    evidence = {}   # candidate -> (site, kind) of its lowest-addressed reference

    def claim(v, body, hi, entries):
        """When an instruction of v's body runs over the known start at its gap's end, the Gaps without that start's
        code, if v's body fits in its gap there; else None."""
        if code_of is None or hi not in code_of or hi in ignored:
            return None
        over = [a for a, insn in body.insns.items() if a < hi < a + insn.size]
        if not over:
            return None
        without = ignored | {hi}
        trial = Gaps(image, program, decoder, set().union(*(c for s, c in code_of.items() if s not in without)),
                     known_data, without)
        gap = trial.gap_of(v)
        if gap is None or tail_exits(body, *gap, entries) != [] or any(not gap[0] <= a < gap[1] for a in body.insns):
            return None
        claimed[hi] = (v, over[0])
        return trial

    def consider(site, value, kind):
        if gaps.gap_of(value) is None:
            return
        old = evidence.get(value)
        if old is None or site < old[0]:
            evidence[value] = (site, kind)

    for site, v in data_pointers(image, gaps):
        consider(site, v, "data")
    for site, v in code_immediates:
        consider(site, v, "imm")

    found = {}
    tried = set()
    called = set()   # candidates some found function calls
    while True:
        new = False
        inner = set()
        for f in found.values():
            inner.update(f.body)
        for v in sorted(set(evidence) - tried):
            tried.add(v)
            lo, hi = gaps.gap_of(v)
            if v not in called and (v in inner or not gaps.at_boundary(v, lo, hi)):
                continue
            entries = set(program.entries()) | set(found) | {v}
            try:
                body = fl.build(v, decoder, program, stop_at=entries)
            except (fl.TranslationError, ValueError):   # undecodable bytes, or a walk off its section's end
                continue
            # A jump out of the gap, or back before the entry, is a tail call when it lands at a function start
            # (0x00080340 ends in a JMP to 0x0008AEB0 in another gap). Each such target becomes a candidate, and v is
            # tried again after it.
            exits = tail_exits(body, lo, hi, entries)
            if exits is None:
                trial = claim(v, body, hi, entries)
                if trial is not None:
                    # v claimed the start at its gap's end: from here on that start's code is a gap, and v is tried
                    # again first, before a candidate inside its body could be.
                    gaps = trial
                    ignored.add(hi)
                    tried.discard(v)
                    new = True
                    break
                continue
            if exits:
                if any(gaps.gap_of(t) is None or (t in tried and t not in found)
                       or (t not in called and not gaps.at_boundary(t, *gaps.gap_of(t))) for _, t in exits):
                    continue
                for s, t in exits:
                    consider(s, t, "jump")
                tried.discard(v)
                new = True
                continue
            if any(not (lo <= a < hi) for a in body.insns):
                continue   # a switch case outside the gap
            end = max(a + body.insns[a].size for a in body.insns)
            site, kind = evidence[v]
            f = Found(v, end - v, gaps.origin_before(v), gaps.section_of(v)[2], f"{kind}@0x{site:08X}")
            f.body = set(body.insns)
            found[v] = f
            inner.update(f.body)
            for s, imm in immediates(body):
                consider(s, imm, "imm")
            for s, t in call_targets(body):
                if gaps.gap_of(t) is not None:
                    called.add(t)
                    consider(s, t, "call")
                    if t not in found:
                        tried.discard(t)   # a pointer's target that failed the boundary passes as a call's
            new = True
        if not new:
            break
    return found
