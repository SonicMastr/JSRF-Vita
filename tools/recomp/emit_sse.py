"""The SSE (and the few MMX/SSE2) instructions (spec M13-D6): XMM registers are the CPU context's four 32-bit lanes,
operated on lane by lane as floats through SSE-result helpers (M15-D13). The estimates and the
float-to-integer conversions go through the seams of spec M10."""
from capstone import x86

import semantics as sem
from emit import OP_IMM, OP_MEM, OP_REG, Untranslatable, hexu

PACKED = {"addps": "+", "subps": "-", "mulps": "*", "divps": "/"}
SCALAR = {"addss": "+", "subss": "-", "mulss": "*", "divss": "/"}
BITWISE = {"andps": "{d} & {s}", "andnps": "~{d} & {s}", "orps": "{d} | {s}", "xorps": "{d} ^ {s}"}

SSE = set(PACKED) | set(SCALAR) | set(BITWISE) | {
    "movss", "movaps", "movups", "movlps", "movhps", "movhlps", "movlhps", "shufps", "unpcklps", "unpckhps",
    "minss", "maxss", "minps", "maxps", "sqrtss", "sqrtps", "rcpss", "rcpps", "rsqrtss", "rsqrtps",
    "comiss", "ucomiss", "cvtsi2ss", "cvtss2si", "cvttss2si", "cmpss", "cmpps", "movmskps", "stmxcsr", "ldmxcsr",
    "movd", "emms", "movq", "movntq",
    "cmpeqss", "cmpltss", "cmpless", "cmpunordss", "cmpneqss", "cmpnltss", "cmpnless", "cmpordss",
    "cmpeqps", "cmpltps", "cmpleps", "cmpunordps", "cmpneqps", "cmpnltps", "cmpnleps", "cmpordps",
}


def handles(insn):
    return insn.mnemonic in SSE


def xmm(insn, op):
    name = insn.reg_name(op.reg)
    if not name.startswith("xmm"):
        raise Untranslatable(f"register {name} in an SSE instruction")
    return f"c.xmm[{int(name[3:])}]"


def lanes(e, insn, op, count):
    """The first `count` lanes of an operand as uint32_t expressions (a register's lanes, or memory's dwords)."""
    if op.type == OP_REG:
        r = xmm(insn, op)
        return [f"{r}.lane[{k}]" for k in range(count)]
    addr = e.address(insn, op)
    if op.type == OP_MEM:
        if count > 1:
            base = e.tmp("ma")
            e.line(f"const uint32_t {base} = {addr};")
            return [f"mem.load32({base} + {4 * k}u)" for k in range(count)]
        return [f"mem.load32({addr})"]
    raise Untranslatable("SSE operand")


def snapshot(e, exprs):
    """Read every lane into temporaries first, so a destination that is also a source is read before written."""
    names = []
    for x in exprs:
        t = e.tmp("l")
        e.line(f"const uint32_t {t} = {x};")
        names.append(t)
    return names


def f(x):
    return f"as_f32({x})"


def emit(e, insn):
    m = insn.mnemonic
    ops = insn.operands
    dst = ops[0] if ops else None
    src = ops[1] if len(ops) > 1 else None

    if m in PACKED or m in SCALAR:
        n = 4 if m in PACKED else 1
        sym = (PACKED.get(m) or SCALAR.get(m))
        fn = {"+": "sse_add", "-": "sse_subtract", "*": "sse_multiply", "/": "sse_divide"}[sym]
        d = snapshot(e, lanes(e, insn, dst, n))
        s = snapshot(e, lanes(e, insn, src, n))
        r = xmm(insn, dst)
        for k in range(n):
            e.line(f"{r}.lane[{k}] = bits_of(game::{fn}({f(d[k])}, {f(s[k])}));")
        return
    if m in BITWISE:
        d = snapshot(e, lanes(e, insn, dst, 4))
        s = snapshot(e, lanes(e, insn, src, 4))
        r = xmm(insn, dst)
        for k in range(4):
            e.line(f"{r}.lane[{k}] = {BITWISE[m].format(d=d[k], s=s[k])};")
        return
    if m in ("minss", "maxss", "minps", "maxps"):
        # MINSS/MAXSS return the second operand unless the first is strictly less/greater: NaNs and equal zeros
        # give the source (spec M10-D4: the ternary in operand order).
        n = 4 if m.endswith("ps") else 1
        cmp = "<" if m.startswith("min") else ">"
        d = snapshot(e, lanes(e, insn, dst, n))
        s = snapshot(e, lanes(e, insn, src, n))
        r = xmm(insn, dst)
        for k in range(n):
            e.line(f"{r}.lane[{k}] = ({f(d[k])} {cmp} {f(s[k])}) ? {d[k]} : {s[k]};")
        return
    if m in ("sqrtss", "sqrtps", "rcpss", "rcpps", "rsqrtss", "rsqrtps"):
        n = 4 if m.endswith("ps") else 1
        fn = {"sqrt": "game::sse_sqrt", "rcp": "game::reciprocal_estimate", "rsqrt": "game::rsqrt_estimate"}[m[:-2]]
        s = snapshot(e, lanes(e, insn, src, n))
        r = xmm(insn, dst)
        for k in range(n):
            e.line(f"{r}.lane[{k}] = bits_of({fn}({f(s[k])}));")
        return
    if m == "movss":
        if dst.type == OP_MEM:
            e.line(f"mem.store32({e.address(insn, dst)}, {xmm(insn, src)}.lane[0]);")
        elif src.type == OP_MEM:
            r = xmm(insn, dst)
            e.line(f"{r}.lane[0] = mem.load32({e.address(insn, src)}); {r}.lane[1] = 0; {r}.lane[2] = 0; "
                   f"{r}.lane[3] = 0;")
        else:
            e.line(f"{xmm(insn, dst)}.lane[0] = {xmm(insn, src)}.lane[0];")
        return
    if m in ("movaps", "movups"):
        if dst.type == OP_MEM:
            addr = e.tmp("ma")
            e.line(f"const uint32_t {addr} = {e.address(insn, dst)};")
            if m == "movaps":
                e.line(f"if ({addr} & 15u) stop({hexu(insn.address)}, \"MOVAPS to a misaligned address\");")
            e.line(f"mem.store128({addr}, {xmm(insn, src)});")
        elif src.type == OP_MEM:
            addr = e.tmp("ma")
            e.line(f"const uint32_t {addr} = {e.address(insn, src)};")
            if m == "movaps":
                e.line(f"if ({addr} & 15u) stop({hexu(insn.address)}, \"MOVAPS from a misaligned address\");")
            e.line(f"{xmm(insn, dst)} = mem.load128({addr});")
        else:
            e.line(f"{xmm(insn, dst)} = {xmm(insn, src)};")
        return
    if m in ("movlps", "movhps"):
        k0 = 0 if m == "movlps" else 2
        if dst.type == OP_MEM:
            addr = e.tmp("ma")
            r = xmm(insn, src)
            e.line(f"const uint32_t {addr} = {e.address(insn, dst)};")
            e.line(f"mem.store32({addr}, {r}.lane[{k0}]); mem.store32({addr} + 4u, {r}.lane[{k0 + 1}]);")
        else:
            addr = e.tmp("ma")
            r = xmm(insn, dst)
            e.line(f"const uint32_t {addr} = {e.address(insn, src)};")
            e.line(f"{r}.lane[{k0}] = mem.load32({addr}); {r}.lane[{k0 + 1}] = mem.load32({addr} + 4u);")
        return
    if m in ("movhlps", "movlhps"):
        d, s = xmm(insn, dst), xmm(insn, src)
        if m == "movhlps":
            e.line(f"{{ const uint32_t a = {s}.lane[2], b = {s}.lane[3]; {d}.lane[0] = a; {d}.lane[1] = b; }}")
        else:
            e.line(f"{{ const uint32_t a = {s}.lane[0], b = {s}.lane[1]; {d}.lane[2] = a; {d}.lane[3] = b; }}")
        return
    if m == "shufps":
        imm = ops[2].imm & 0xFF
        d = snapshot(e, lanes(e, insn, dst, 4))
        s = snapshot(e, lanes(e, insn, src, 4))
        r = xmm(insn, dst)
        picks = [d[imm & 3], d[(imm >> 2) & 3], s[(imm >> 4) & 3], s[(imm >> 6) & 3]]
        for k in range(4):
            e.line(f"{r}.lane[{k}] = {picks[k]};")
        return
    if m in ("unpcklps", "unpckhps"):
        d = snapshot(e, lanes(e, insn, dst, 4))
        s = snapshot(e, lanes(e, insn, src, 4))
        r = xmm(insn, dst)
        lo = 0 if m == "unpcklps" else 2
        for k, v in enumerate((d[lo], s[lo], d[lo + 1], s[lo + 1])):
            e.line(f"{r}.lane[{k}] = {v};")
        return
    if m in ("comiss", "ucomiss"):
        d = snapshot(e, lanes(e, insn, dst, 1))[0]
        s = snapshot(e, lanes(e, insn, src, 1))[0]
        a, b = f(d), f(s)
        unordered = f"!({a} < {b} || {a} > {b} || {a} == {b})"
        e.set_flag(insn, sem.ZF, f"{a} == {b} || {unordered}")
        e.set_flag(insn, sem.PF, unordered)
        e.set_flag(insn, sem.CF, f"{a} < {b} || {unordered}")
        e.set_flag(insn, sem.OF, "false")
        e.set_flag(insn, sem.SF, "false")
        return
    if m == "cvtsi2ss":
        v = e.read(insn, src)
        e.line(f"{xmm(insn, dst)}.lane[0] = bits_of(float(int32_t({v})));")
        return
    if m in ("cvtss2si", "cvttss2si"):
        s = snapshot(e, lanes(e, insn, src, 1))[0]
        fn = "game::truncate_to_int32" if m == "cvttss2si" else "game::round_to_int32"
        e.line(e.write(insn, dst, f"uint32_t({fn}({f(s)}))"))
        return
    if m.startswith("cmp") and (m.endswith("ss") or m.endswith("ps")):
        predicates = ["eq", "lt", "le", "unord", "neq", "nlt", "nle", "ord"]
        if m in ("cmpss", "cmpps"):
            pred = predicates[ops[2].imm & 7]
        else:
            pred = m[3:-2]
        n = 4 if m.endswith("ps") else 1
        d = snapshot(e, lanes(e, insn, dst, n))
        s = snapshot(e, lanes(e, insn, src, n))
        r = xmm(insn, dst)
        for k in range(n):
            a, b = f(d[k]), f(s[k])
            test = {"eq": f"{a} == {b}", "lt": f"{a} < {b}", "le": f"{a} <= {b}",
                    "unord": f"!({a} == {a} && {b} == {b})", "neq": f"!({a} == {b})", "nlt": f"!({a} < {b})",
                    "nle": f"!({a} <= {b})", "ord": f"({a} == {a} && {b} == {b})"}[pred]
            e.line(f"{r}.lane[{k}] = ({test}) ? 0xFFFFFFFFu : 0u;")
        return
    if m == "movmskps":
        r = xmm(insn, src)
        e.line(e.write(insn, dst, f"(({r}.lane[0] >> 31) | (({r}.lane[1] >> 31) << 1) | "
                                  f"(({r}.lane[2] >> 31) << 2) | (({r}.lane[3] >> 31) << 3))"))
        return
    if m == "stmxcsr":
        # PE reported set (game/recomp/ops.h, kMxcsrPrecision): the translation does not collect its own SSE flags.
        e.line(f"mem.store32({e.address(insn, dst)}, c.mxcsr | kMxcsrPrecision);")
        return
    if m == "ldmxcsr":
        e.line(f"c.mxcsr = mem.load32({e.address(insn, dst)});")
        return
    if m == "movd":
        if dst.type == OP_REG and insn.reg_name(dst.reg).startswith("xmm"):
            r = xmm(insn, dst)
            e.line(f"{r}.lane[0] = {e.read(insn, src)}; {r}.lane[1] = 0; {r}.lane[2] = 0; {r}.lane[3] = 0;")
            return
        if src.type == OP_REG and insn.reg_name(src.reg).startswith("xmm"):
            e.line(e.write(insn, dst, f"{xmm(insn, src)}.lane[0]"))
            return
        raise Untranslatable("MMX movd")
    if m in ("movq", "movntq"):
        # MMX's 64-bit moves (D3D's push-buffer copies at 0x00198FD0 and 0x001993A0, the only MMX in the XBE): the
        # MM registers are Cpu::mm. MOVNTQ's non-temporal hint changes nothing a program can see.
        def mm(op):
            name = insn.reg_name(op.reg)
            if not name.startswith("mm"):
                raise Untranslatable(f"register {name} in an MMX move")
            return f"c.mm[{name[2:]}]"
        if dst.type == OP_REG and src.type == OP_REG:
            e.line(f"{mm(dst)} = {mm(src)};")
        elif dst.type == OP_REG:
            e.line(f"{mm(dst)} = mem.load64({e.address(insn, src)});")
        else:
            e.line(f"mem.store64({e.address(insn, dst)}, {mm(src)});")
        return
    if m == "emms":
        return
    raise Untranslatable(f"no translation for SSE '{m}'")
