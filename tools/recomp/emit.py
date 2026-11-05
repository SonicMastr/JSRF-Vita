"""C++ for one function (spec M13-D2..D7): the integer instructions, flags, memory, control flow and calls. The x87
and SSE families are in emit_x87.py and emit_sse.py.

The generated function is `void f_XXXXXXXX(Cpu& c)`. Registers and flags are locals; guest memory goes through the
runtime's load/store helpers (game/include/game/recomp/cpu.h). Calls use the JSRF_RC_* macros of the generated
header, so one translation serves both the hybrid host (a real x86 call of whatever is at the address) and the
native build (a C++ call).
"""
from capstone import x86

import flow as fl
import semantics as sem

OP_REG, OP_IMM, OP_MEM = x86.X86_OP_REG, x86.X86_OP_IMM, x86.X86_OP_MEM

GPR = ("eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi")

# Register names -> (the 32-bit local, bits, shift).
REGS = {}
for full in GPR:
    REGS[full] = (full, 32, 0)
    REGS[full[1:]] = (full, 16, 0)            # ax, cx, ...; sp, bp, si, di
for full, lo, hi in (("eax", "al", "ah"), ("ecx", "cl", "ch"), ("edx", "dl", "dh"), ("ebx", "bl", "bh")):
    REGS[lo] = (full, 8, 0)
    REGS[hi] = (full, 8, 8)

MASK = {8: "0xFFu", 16: "0xFFFFu", 32: "0xFFFFFFFFu"}


def hexu(v):
    return f"0x{v & 0xFFFFFFFF:08X}u"


# The D3D globals the game stores into directly, the XDK's inline shadows (docs/superpowers/notes/2026-10-02-m3a-surface.md
# §2; game/recomp/cpu.h kShadowRegionBegin..kShadowRegionEnd). Spec M26-D6.
SHADOW_REGION = (0x0019DCE0, 0x0019E340)


def names_shadow_region(insns):
    """Whether any instruction names an address in the shadow region, as a memory operand's displacement or as an
    immediate (0x001564B0 loads 0x0019DF20 into ESI and stores through it). Such a function reaches guest memory through
    ShadowMemory, whose stores tell the runtime when they land in the region (spec M26-D6)."""
    lo, hi = SHADOW_REGION
    for insn in insns.values():
        for op in insn.operands:
            if op.type == OP_MEM:
                value = op.mem.disp & 0xFFFFFFFF
            elif op.type == OP_IMM:
                value = op.imm & 0xFFFFFFFF
            else:
                continue
            if lo <= value < hi:
                return True
    return False


class Untranslatable(Exception):
    pass


class FunctionEmitter:
    def __init__(self, flow, ctx):
        self.flow = flow
        self.ctx = ctx              # the Translation: names, summaries, the program
        self.out = []
        self.temp = 0
        self.flags_used = set()
        self.x87 = None             # set by emit_x87.attach

    # --- output ------------------------------------------------------------------------------------------------

    def line(self, text):
        self.out.append("        " + text)

    def tmp(self, prefix="t"):
        self.temp += 1
        return f"{prefix}{self.temp}"

    # --- operands ----------------------------------------------------------------------------------------------

    def reg_read(self, name):
        full, bits, shift = REGS[name]
        if bits == 32:
            return full
        if bits == 16:
            return f"uint32_t(uint16_t({full}))"
        if shift:
            return f"uint32_t(uint8_t({full} >> 8))"
        return f"uint32_t(uint8_t({full}))"

    def reg_write(self, name, expr):
        full, bits, shift = REGS[name]
        if bits == 32:
            return f"{full} = {expr};"
        if bits == 16:
            return f"{full} = ({full} & 0xFFFF0000u) | uint16_t({expr});"
        if shift:
            return f"{full} = ({full} & 0xFFFF00FFu) | (uint32_t(uint8_t({expr})) << 8);"
        return f"{full} = ({full} & 0xFFFFFF00u) | uint8_t({expr});"

    def address(self, insn, op):
        mem = op.mem
        parts = []
        if mem.segment != 0:
            seg = insn.reg_name(mem.segment)
            if seg == "fs":
                # fs:[0] is the thread's exception list (the TIB), every other offset its KPCR (cpu.h, spec §6.2).
                if mem.base != 0 or mem.index != 0:
                    raise Untranslatable("fs: with a register in the address")
                parts.append("c.tib_base" if mem.disp == 0 else "c.fs_base")
            elif seg not in ("ds", "ss", "es", "cs"):
                raise Untranslatable(f"segment {seg}")
        if mem.base != 0:
            parts.append(REGS[insn.reg_name(mem.base)][0])
        if mem.index != 0:
            idx = REGS[insn.reg_name(mem.index)][0]
            parts.append(idx if mem.scale == 1 else f"{idx} * {mem.scale}u")
        if mem.disp != 0 or not parts:
            parts.append(hexu(mem.disp))
        if len(parts) == 1:
            return parts[0] if parts[0].startswith("0x") or parts[0] in GPR else f"uint32_t({parts[0]})"
        return f"uint32_t({' + '.join(parts)})"

    def load(self, size, addr):
        return {1: f"uint32_t(mem.load8({addr}))", 2: f"uint32_t(mem.load16({addr}))", 4: f"mem.load32({addr})"}[size]

    def store(self, size, addr, expr):
        return {1: f"mem.store8({addr}, uint8_t({expr}));", 2: f"mem.store16({addr}, uint16_t({expr}));",
                4: f"mem.store32({addr}, {expr});"}[size]

    def imm(self, op, bits):
        return hexu(op.imm & ((1 << bits) - 1))

    def read(self, insn, op, bits=None, addr=None):
        """An operand's value as a uint32_t expression (zero-extended)."""
        if op.type == OP_REG:
            return self.reg_read(insn.reg_name(op.reg))
        if op.type == OP_IMM:
            return self.imm(op, bits or op.size * 8)
        if op.type == OP_MEM:
            return self.load(op.size, addr or self.address(insn, op))
        raise Untranslatable("operand type")

    def write(self, insn, op, expr, addr=None):
        if op.type == OP_REG:
            return self.reg_write(insn.reg_name(op.reg), expr)
        if op.type == OP_MEM:
            return self.store(op.size, addr or self.address(insn, op), expr)
        raise Untranslatable("write to a non-lvalue")

    def mem_addr(self, insn, op):
        """For a memory operand that is read and written: compute its address once."""
        if op.type != OP_MEM:
            return None
        name = self.tmp("ma")
        self.line(f"const uint32_t {name} = {self.address(insn, op)};")
        return name

    # --- flags -------------------------------------------------------------------------------------------------

    def live(self, insn):
        return self.flow.flags_live_after.get(insn.address, frozenset())

    def set_flag(self, insn, flag, expr):
        if flag in self.live(insn):
            self.flags_used.add(flag)
            self.line(f"{flag} = {expr};")

    def result_flags(self, insn, r, bits):
        self.set_flag(insn, sem.ZF, f"{r} == 0")
        self.set_flag(insn, sem.SF, f"(({r} >> {bits - 1}) & 1) != 0")
        self.set_flag(insn, sem.PF, f"parity({r})")

    def cond(self, cc):
        reads, expr = sem.CONDITIONS[cc]
        self.flags_used.update(reads)
        return expr

    # --- control flow and calls --------------------------------------------------------------------------------

    def sync_out(self):
        self.line("c.eax = eax; c.ecx = ecx; c.edx = edx; c.ebx = ebx; c.esp = esp; c.ebp = ebp; c.esi = esi; "
                  "c.edi = edi;")

    def sync_in(self):
        self.line("eax = c.eax; ecx = c.ecx; edx = c.edx; ebx = c.ebx; esp = c.esp; ebp = c.ebp; esi = c.esi; "
                  "edi = c.edi;")

    def goto_or_tail(self, insn, target):
        """The statement that transfers control to `target` from `insn`."""
        if target in self.flow.tail_calls.values() and target not in self.flow.insns:
            return self.tail_call_text(target)
        if target not in self.flow.insns:
            return self.tail_call_text(target)
        return self.goto_label(insn, target)

    def goto_label(self, insn, target):
        """A jump to `target` inside the function. A backward jump closes a loop: x86 reads guest memory on every
        iteration, and another guest thread may change it (CRI's idle-counter thread 0x0013B180 polls a flag), so the
        jump passes a compiler barrier first. Without one, a loop whose body has no call could keep a guest dword in a
        register for good once the base is a local (spec M16-D9). The barrier is no instruction."""
        if target <= insn.address:
            return f"{{ JSRF_RC_LOOP_BARRIER(); goto L_{target:08X}; }}"
        return f"goto L_{target:08X};"

    def pass_flags(self, target):
        """The statement that hands the flags `target` reads at its entry over in c.eflags (spec M13-D4)."""
        needed = self.ctx.entry_flags(target)
        if not needed:
            return ""
        self.flags_used.update(needed)
        bits = {sem.CF: "1u", sem.PF: "4u", sem.ZF: "0x40u", sem.SF: "0x80u", sem.OF: "0x800u"}
        parts = " | ".join(f"({f} ? {bits[f]} : 0u)" for f in sorted(needed))
        return f"c.eflags = 0x2u | {parts}; "

    def tail_call_text(self, target):
        callee = self.ctx.callee_name(target)
        float_in = (self.x87.before_tail_call() if self.x87 else "") + self.pass_flags(target)
        sync = ("c.eax = eax; c.ecx = ecx; c.edx = edx; c.ebx = ebx; c.esp = esp; c.ebp = ebp; c.esi = esi; "
                "c.edi = edi;")
        if callee:
            return f"{{ {float_in}{sync} JSRF_RC_TAIL({hexu(target)}, {callee}); return; }}"
        return f"{{ {float_in}{sync} JSRF_RC_TAIL_EXTERNAL({hexu(target)}); return; }}"

    def call(self, insn):
        ret = insn.address + insn.size
        op = insn.operands[0]
        if op.type == OP_IMM and (op.imm & 0xFFFFFFFF) == fl.FTOL:
            # _ftol: ST0 truncated toward zero into EDX:EAX and popped, with the registers and stack bytes the CRT's own
            # leaves (game/recomp/ops.h crt_ftol, spec M11-D6).
            self.line(f"crt_ftol({self.x87.st(insn.address, 0)}, esp, {hexu(ret)}, ebp, c.x87_control, eax, ecx, edx);")
            pop = self.x87.pop(insn.address, 1)
            if pop:
                self.line(pop)
            return
        self.sync_out()
        if op.type == OP_IMM:
            target = op.imm & 0xFFFFFFFF
            callee = self.ctx.callee_name(target)
            flags = self.pass_flags(target)
            if flags:
                self.line(flags)
            if callee:
                self.line(f"JSRF_RC_CALL({hexu(target)}, {callee}, {hexu(ret)});")
            else:
                self.line(f"JSRF_RC_CALL_EXTERNAL({hexu(target)}, {hexu(ret)});")
        else:
            target = self.read(insn, op)
            self.line(f"JSRF_RC_CALL_INDIRECT({target}, {hexu(ret)});")
        self.sync_in()
        if self.x87:
            self.x87.after_call(insn)

    def ret(self, insn):
        n = insn.operands[0].imm if insn.operands else 0
        if self.x87:
            self.line(self.x87.before_exit().rstrip())
        self.line(f"esp += {4 + n}u;")
        self.sync_out()
        self.line("return;")

    # --- the function ------------------------------------------------------------------------------------------

    def emit(self, name):
        import emit_int
        import emit_sse
        import emit_x87
        emit_x87.attach(self)
        order = self.flow.order
        # Where control goes after each instruction that does not end its path: its fall-through, which needs a goto
        # (and a label) when it is not the next instruction in address order.
        fall = {}
        for i, a in enumerate(order):
            insn = self.flow.insns[a]
            m = insn.mnemonic
            if fl.is_terminator(insn) or a in self.flow.switches:
                continue
            if a in self.flow.tail_calls and not (m.startswith("j") and m != "jmp"):
                continue   # falls into another function: a tail call
            nxt = a + insn.size
            fall[a] = nxt
            if nxt in self.flow.insns and (i + 1 >= len(order) or order[i + 1] != nxt):
                self.flow.labels.add(nxt)
        self.flow.labels.add(self.flow.entry)
        body_start = len(self.out)
        for i, a in enumerate(order):
            insn = self.flow.insns[a]
            if a in self.flow.labels:
                self.out.append(f"    L_{a:08X}:")
            self.line(f"// {a:08X}: {insn.mnemonic} {insn.op_str}".rstrip())
            self.out.append("        {")
            mark = len(self.out)
            m = insn.mnemonic
            if self.x87 and not self.x87.reachable(a):
                self.line(f"stop({hexu(a)}, \"code the x87 analysis found unreachable\");")
            elif m == "call":
                self.call(insn)
            elif m in ("ret", "retn"):
                self.ret(insn)
            elif a in self.flow.switches:
                self.switch(insn)
            elif sem.is_x87(insn):
                emit_x87.emit(self, insn)
            elif emit_sse.handles(insn):
                emit_sse.emit(self, insn)
            else:
                emit_int.emit(self, insn)
            if a in self.flow.tail_calls and not (m.startswith("j") or fl.is_terminator(insn)):
                self.line(self.tail_call_text(self.flow.tail_calls[a]))   # falls into another function
            elif a in fall:
                nxt = fall[a]
                if nxt not in self.flow.insns:
                    self.line(f"stop({hexu(nxt)}, \"fell off the end of the translated code\");")
                elif i + 1 >= len(order) or order[i + 1] != nxt:
                    self.line(f"goto L_{nxt:08X};")
            for j in range(mark, len(self.out)):
                self.out[j] = "    " + self.out[j]
            self.out.append("        }")
        body = self.out[body_start:]
        head = [f"void {name}(Cpu& JSRF_RC_RESTRICT c) {{",
                "    uint32_t eax = c.eax, ecx = c.ecx, edx = c.edx, ebx = c.ebx, esp = c.esp, ebp = c.ebp, "
                "esi = c.esi, edi = c.edi;",
                # guest memory, as the build reaches it (game/recomp/cpu.h, spec M16-D9); with each store into the D3D
                # shadow region reported when the function names the region (spec M26-D6)
                "    const ShadowMemory mem;" if names_shadow_region(self.flow.insns) else "    const Memory mem;"]
        flags = [f for f in (sem.CF, sem.PF, sem.ZF, sem.SF, sem.OF) if f in self.flags_used | self.flow.flags_in]
        if flags:
            head.append("    bool " + ", ".join(f"{f} = false" for f in flags) + ";")
        if self.x87:
            head.extend(self.x87.declarations())
        bits = {sem.CF: "1u", sem.PF: "4u", sem.ZF: "0x40u", sem.SF: "0x80u", sem.OF: "0x800u"}
        for f in sorted(self.flow.flags_in):   # entered with live flags: the jumper passed them in c.eflags
            head.append(f"    {f} = (c.eflags & {bits[f]}) != 0;")
        if order[0] != self.flow.entry:
            head.append(f"    goto L_{self.flow.entry:08X};")
        return "\n".join(head) + "\n" + "\n".join(body) + "\n}\n"

    def switch(self, insn):
        """A table jump (tables.py): the row is read from guest memory, as the original reads it, and switched on. Each
        row the translator found is a case: a label, a tail call, or, for a zero row, a stop (the original would jump
        to address 0). Any other row, which the game wrote into the table later (they are in .data), is an indirect
        tail call through the dispatch table; with values on the static x87 stack, which an indirect call cannot pass
        on, that case stops instead (flow.analyse_x87)."""
        sw = self.flow.switches[insn.address]
        op = insn.operands[0]
        target = self.tmp("jt")
        self.line(f"const uint32_t {target} = {self.read(insn, op)};")
        self.line(f"switch ({target}) {{")
        for t in sw.targets:
            self.line(f"case {hexu(t)}: {self.goto_label(insn, t)}")
        for t in sw.outside:
            self.line(f"case {hexu(t)}: {self.tail_call_text(t)}")
        if sw.zero:
            self.line(f"case 0x00000000u: stop({hexu(insn.address)}, \"a zero row of the jump table\");")
        if self.flow.x87_static and self.flow.x87_depth.get(insn.address):
            self.line(f"default: stop({hexu(insn.address)}, \"a row the jump table did not hold when translated, with "
                      f"values on the x87 stack\");")
        else:
            float_in = self.x87.before_tail_call() if self.x87 else ""
            sync = ("c.eax = eax; c.ecx = ecx; c.edx = edx; c.ebx = ebx; c.esp = esp; c.ebp = ebp; c.esi = esi; "
                    "c.edi = edi;")
            self.line(f"default: {{ {float_in}{sync} JSRF_RC_TAIL_INDIRECT({target}); return; }}")
        self.line("}")
