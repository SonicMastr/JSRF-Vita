"""The x87 instructions (spec M13-D5).

Two models of the register stack. The static one, used when flow.analyse_x87 resolved every instruction's depth:
the stack's slots are double locals x0..x7, slot k holding the value pushed when the depth was k, so ST(i) at depth
d is x(d-1-i), and pushes and pops are only bookkeeping. The dynamic one, the fallback: the stack lives in the CPU
context (c.st, c.st_top), with the same instructions.

Doubles hold the x87's values exactly at the game's 53-bit precision (the CRT's _controlfp(_PC_53), 0x0017DB1E), apart
from the x87's wider exponent near overflow and underflow.
"""
from capstone import x86

import semantics as sem
from emit import OP_MEM, OP_REG, Untranslatable, hexu

CONSTANTS = {"fld1": "1.0", "fldz": "0.0", "fldpi": "3.141592653589793", "fldl2e": "1.4426950408889634",
             "fldl2t": "3.3219280948873622", "fldlg2": "0.3010299956639812", "fldln2": "0.6931471805599453"}


class StaticModel:
    def __init__(self, e):
        self.e = e
        self.max_slot = 0

    def depth(self, a):
        return self.e.flow.x87_depth[a]

    def st(self, a, i):
        d = self.depth(a)
        slot = d - 1 - i
        if slot < 0:
            raise Untranslatable(f"ST({i}) below the stack at 0x{a:08X}")
        return f"x{slot}"

    def push(self, a, value, extra=0):
        """The value pushed: when it is the extra'th push of the instruction (0 the first), counting from the depth
        before it, after `pops` earlier in the same instruction are already accounted by the caller."""
        slot = self.depth(a) + extra
        self.max_slot = max(self.max_slot, slot + 1)
        return f"x{slot} = {value};"

    def push_after_pop(self, a, pops, value):
        slot = self.depth(a) - pops
        self.max_slot = max(self.max_slot, slot + 1)
        return f"x{slot} = {value};"

    def pop(self, a, n):
        return ""

    def status_depth(self, a):
        return str(self.depth(a))

    def reachable(self, a):
        return self.e.flow.x87_depth.get(a) is not None

    def before_tail_call(self):
        # The static stack is empty at a tail call (or holds the jump's float result, as at a RET).
        return self.before_exit()

    def before_exit(self):
        if self.e.flow.returns_float:
            return "c.st0 = x0; c.returns_float = 1u; "
        return "c.returns_float = 0u; "

    def after_call(self, insn):
        nxt = insn.address + insn.size
        d = self.e.flow.x87_depth.get(nxt)
        if d == 1:
            self.max_slot = max(self.max_slot, 1)
            self.e.line("x0 = c.st0;")

    def declarations(self):
        lines = ["    uint16_t fsw = c.x87_status;"]
        if self.max_slot:
            lines.append("    double " + ", ".join(f"x{k} = 0" for k in range(self.max_slot)) + ";")
        return lines


class DynamicModel:
    def __init__(self, e):
        self.e = e

    def st(self, a, i):
        return f"c.st[c.st_top - {1 + i}]"

    def push(self, a, value, extra=0):
        return f"c.st[c.st_top & 7] = {value}; ++c.st_top;"

    def push_after_pop(self, a, pops, value):
        return f"c.st_top -= {pops}; c.st[c.st_top & 7] = {value}; ++c.st_top;"

    def pop(self, a, n):
        return f"c.st_top -= {n};"

    def status_depth(self, a):
        return "c.st_top"

    def reachable(self, a):
        return True

    def before_tail_call(self):
        # The jump's target takes the values where they are: in Cpu::st for a translation, pushed onto the FPU by the
        # hybrid host's call out for x86 code (0x00143280 tail-jumps to _ftol with its argument there).
        return ""

    def before_exit(self):
        # The top value leaves as the result in ST0 (Cpu::st0); any below it stay on the dynamic stack, where a caller
        # left them (the CRT's _ftol is called with the caller's own values under its argument, 0x0006161C). The
        # caller's after-call puts the result back on top of them.
        return ("if (c.st_top != 0) { c.st0 = c.st[c.st_top - 1]; c.returns_float = 1u; c.st_top -= 1; } "
                "else { c.returns_float = 0u; } ")

    def after_call(self, insn):
        self.e.line("if (c.returns_float) { c.st[c.st_top & 7] = c.st0; ++c.st_top; }")

    def declarations(self):
        return ["    uint16_t fsw = c.x87_status;"]


def attach(e):
    e.x87 = StaticModel(e) if e.flow.x87_static else DynamicModel(e)


def mem_value(e, insn, op, integer=False):
    addr = e.address(insn, op)
    if integer:
        return {2: f"double(int16_t(mem.load16({addr})))", 4: f"double(int32_t(mem.load32({addr})))",
                8: f"x87_fild_i64(int64_t(mem.load64({addr})))"}[op.size]
    # A denormal single or double sets the status word's DE (game/recomp/ops.h x87_f32).
    return {4: f"x87_f32(c, mem.load32({addr}))", 8: f"x87_f64(c, mem.load64({addr}))", 10: f"load_f80({addr})"}[op.size]


def emit(e, insn):
    m = insn.mnemonic
    a = insn.address
    x = e.x87
    ops = insn.operands
    st = lambda i: x.st(a, i)

    def reg_index(op):
        return sem.st_index(insn, op.reg)

    if m in CONSTANTS:
        e.line(x.push(a, CONSTANTS[m]))
        return
    if m in ("fld", "fild"):
        op = ops[0]
        if op.type == OP_REG:
            v = e.tmp("v")
            e.line(f"const double {v} = {st(reg_index(op))};")
            e.line(x.push(a, v))
        else:
            e.line(x.push(a, mem_value(e, insn, op, integer=(m == "fild"))))
        return
    if m in ("fst", "fstp"):
        op = ops[0]
        if op.type == OP_REG:
            e.line(f"{st(reg_index(op))} = {st(0)};")
        else:
            addr = e.address(insn, op)
            # The conversion (with its UE, game/recomp/ops.h x87_fst_f32) is the helper's; the write is the function's
            # own Memory, so a native build stores from DirectMemory's base (spec M16-D9, M18 T5.2).
            store = {4: f"mem.store_f32({addr}, x87_fst_f32(c, {st(0)}));",
                     8: f"mem.store_f64({addr}, x87_fst_f64(c, {st(0)}));",
                     10: f"store_f80({addr}, {st(0)});"}[op.size]
            e.line(store)
        if m == "fstp":
            e.line(x.pop(a, 1))
        return
    if m in ("fist", "fistp", "fisttp"):
        op = ops[0]
        bits = op.size * 8
        addr = e.address(insn, op)
        control = "0x0C00u" if m == "fisttp" else "c.x87_control"   # FISTTP always truncates
        value = f"x87_to_int<{bits}>({st(0)}, uint16_t({control}))"
        e.line({16: f"mem.store16({addr}, uint16_t({value}));", 32: f"mem.store32({addr}, uint32_t({value}));",
                64: f"mem.store64({addr}, uint64_t({value}));"}[bits])
        if m != "fist":
            e.line(x.pop(a, 1))
        return
    arith = {"fadd": "+", "fsub": "-", "fsubr": "-", "fmul": "*", "fdiv": "/", "fdivr": "/"}
    arithmetic_helper = {"+": "x87_add", "-": "x87_subtract", "*": "x87_multiply", "/": "x87_divide"}
    base = m[:-1] if m.endswith("p") and m[:-1] in arith else m
    if m.startswith("fi") and "f" + m[2:] in arith:   # fiadd, fisub, fisubr, fimul, fidiv, fidivr
        op = ops[0]
        reverse = m.endswith("r")
        sym = arith["f" + m[2:]]
        v = mem_value(e, insn, op, integer=True)
        fn = arithmetic_helper[sym]
        expr = f"{fn}({v}, {st(0)})" if reverse else f"{fn}({st(0)}, {v})"
        e.line(f"{st(0)} = {expr};")
        return
    if base in arith:
        reverse = base.endswith("r")
        sym = arith[base]
        fn = arithmetic_helper[sym]
        pop = m.endswith("p")
        if not ops:   # faddp etc. with no operand: ST(1) op= ST0
            target = st(1)
            expr = f"{fn}({st(0)}, {st(1)})" if reverse else f"{fn}({st(1)}, {st(0)})"
        elif ops[0].type == OP_MEM:
            v = mem_value(e, insn, ops[0])
            target = st(0)
            expr = f"{fn}({v}, {st(0)})" if reverse else f"{fn}({st(0)}, {v})"
        elif len(ops) == 1 and not pop:
            i = reg_index(ops[0])   # ST0 = ST0 op ST(i)
            target = st(0)
            expr = f"{fn}({st(i)}, {st(0)})" if reverse else f"{fn}({st(0)}, {st(i)})"
        else:
            i = reg_index(ops[0])   # ST(i) = ST(i) op ST0
            target = st(i)
            expr = f"{fn}({st(0)}, {st(i)})" if reverse else f"{fn}({st(i)}, {st(0)})"
        e.line(f"{target} = {expr};")
        if pop:
            e.line(x.pop(a, 1))
        return
    if m in ("fcom", "fcomp", "fcompp", "fucom", "fucomp", "fucompp", "ftst"):
        if m == "ftst":
            other = "0.0"
        elif not ops:
            other = st(1)
        elif ops[0].type == OP_MEM:
            other = mem_value(e, insn, ops[0])
        else:
            other = st(reg_index(ops[0]))
        e.line(f"fsw = x87_compare({st(0)}, {other});")
        pops = {"fcomp": 1, "fucomp": 1, "fcompp": 2, "fucompp": 2}.get(m, 0)
        if pops:
            e.line(x.pop(a, pops))
        return
    if m in ("fcomi", "fucomi", "fcomip", "fucomip", "fcompi", "fucompi"):
        other = st(reg_index(ops[-1]))
        s, o = e.tmp("s"), e.tmp("o")
        e.line(f"const double {s} = {st(0)}; const double {o} = {other};")
        unordered = f"!({s} < {o} || {s} > {o} || {s} == {o})"
        e.set_flag(insn, sem.ZF, f"{s} == {o} || {unordered}")
        e.set_flag(insn, sem.PF, unordered)
        e.set_flag(insn, sem.CF, f"{s} < {o} || {unordered}")
        e.set_flag(insn, sem.OF, "false")
        e.set_flag(insn, sem.SF, "false")
        if m.endswith("p") or m.endswith("pi"):
            e.line(x.pop(a, 1))
        return
    if m == "fxam":
        e.line(f"fsw = x87_examine({st(0)});")
        return
    if m in ("fnstsw", "fstsw"):
        op = ops[0]
        word = f"x87_status_word(fsw, {x.status_depth(a)}, c.x87_status)"
        if op.type == OP_REG:
            e.line(f"eax = (eax & 0xFFFF0000u) | {word};")
        else:
            e.line(f"mem.store16({e.address(insn, op)}, uint16_t({word}));")
        return
    if m in ("fnstcw", "fstcw"):
        e.line(f"mem.store16({e.address(insn, ops[0])}, c.x87_control);")
        return
    if m == "fldcw":
        # The control word as FNSTCW reads it back: reserved bit 6 is always 1 and bits 7 and 13-15 always 0 (the
        # defaults 0x027F and 0x037F show it; the CRT's __ctrlfp at 0x0017F03A returns it).
        e.line(f"c.x87_control = uint16_t((mem.load16({e.address(insn, ops[0])}) & 0x1F3Fu) | 0x0040u);")
        # The translation computes at 53 bits (doubles). A lower precision (24 bits, or the reserved encoding) would be
        # computed wrongly, so it stops. 64 bits is computed at 53: the CRT's floor and ceil (0x0017C61D, 0x0017C54F)
        # set it with a directed rounding around FRNDINT, whose integer result is the same at either precision.
        e.line(f"if ((c.x87_control & 0x0300u) < 0x0200u) stop({hexu(a)}, \"FLDCW sets a precision below 53 bits\");")
        return
    if m in ("fnclex", "fclex"):
        e.line("c.x87_status &= uint16_t(~kX87StickyMask);")
        return
    if m in ("wait", "fwait", "fnop", "ffree"):
        return
    if m == "fninit":
        if isinstance(x, DynamicModel):
            e.line("c.st_top = 0;")
        e.line("c.x87_control = 0x037Fu; fsw = 0; c.x87_status = 0;")
        return
    if m == "fxch":
        i = reg_index(ops[-1]) if ops else 1
        t = e.tmp("v")
        e.line(f"const double {t} = {st(0)}; {st(0)} = {st(i)}; {st(i)} = {t};")
        return
    unary = {"fchs": "-{0}", "fabs": "std::fabs({0})", "fsqrt": "x87_sqrt({0})",
             "frndint": "x87_round({0}, c.x87_control)", "fsin": "x87_fsin({0})", "fcos": "x87_fcos({0})",
             "f2xm1": "x87_f2xm1({0})"}
    if m in unary:
        e.line(f"{st(0)} = {unary[m].format(st(0))};")
        return
    if m == "fsincos":
        v = e.tmp("v")
        e.line(f"const double {v} = {st(0)};")
        e.line(f"{st(0)} = x87_fsin({v});")
        e.line(x.push(a, f"x87_fcos({v})"))
        return
    if m == "fptan":
        e.line(f"{st(0)} = x87_fptan({st(0)});")
        e.line(x.push(a, "1.0"))
        return
    two = {"fpatan": "x87_fpatan({1}, {0})", "fyl2x": "x87_fyl2x({0}, {1})", "fyl2xp1": "x87_fyl2xp1({0}, {1})"}
    if m in two:
        # ST1 = f(ST0, ST1), then pop: the result ends in ST0.
        e.line(f"{st(1)} = {two[m].format(st(0), st(1))};")
        e.line(x.pop(a, 1))
        return
    if m == "fscale":
        e.line(f"{st(0)} = x87_fscale({st(0)}, {st(1)});")
        return
    if m in ("fprem", "fprem1"):
        near = "true" if m == "fprem1" else "false"
        e.line(f"{{ const double a = {st(0)}, b = {st(1)}; fsw = x87_remainder_status(fsw, a, b, {near}); "
               f"{st(0)} = {'x87_fprem1(a, b)' if m == 'fprem1' else 'x87_fprem(a, b)'}; }}")
        return
    if m.startswith("fcmov"):
        cond, reads = {"fcmovb": ("cf", {"cf"}), "fcmovnb": ("!cf", {"cf"}), "fcmove": ("zf", {"zf"}),
                       "fcmovne": ("!zf", {"zf"}), "fcmovbe": ("(cf || zf)", {"cf", "zf"}),
                       "fcmovnbe": ("(!cf && !zf)", {"cf", "zf"}), "fcmovu": ("pf", {"pf"}),
                       "fcmovnu": ("!pf", {"pf"})}[m]
        e.flags_used.update(reads)
        e.line(f"if ({cond}) {st(0)} = {st(reg_index(ops[-1]))};")
        return
    raise Untranslatable(f"no translation for x87 '{m}'")
