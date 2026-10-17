"""The integer instructions (spec M13-D3, D4): moves, arithmetic and its flags, shifts, bit operations, the stack,
conditional moves and sets, jumps, and the string instructions. Each handler writes C++ for one instruction through
the FunctionEmitter `e`; it computes only the flags something reads later (e.live(insn))."""
from capstone import x86

import flow as fl
import semantics as sem
from emit import GPR, OP_IMM, OP_MEM, OP_REG, REGS, Untranslatable, hexu

HANDLERS = {}


def handles(*names):
    def register(fn):
        for n in names:
            HANDLERS[n] = fn
        return fn
    return register


def emit(e, insn):
    m = insn.mnemonic
    if insn.prefix[0] == 0xF0 and m not in ("lock",):
        return emit_locked(e, insn)
    h = HANDLERS.get(m)
    if h is None:
        for prefix, fn in (("set", setcc), ("cmov", cmovcc)):
            if sem.condition_of(m, prefix):
                return fn(e, insn)
        if m.startswith("j") and sem.condition_of(m, "j"):
            return jcc(e, insn)
        raise Untranslatable(f"no translation for '{m}'")
    return h(e, insn)


def bits_of(op):
    return op.size * 8


def mask(bits, expr):
    return expr if bits == 32 else f"(({expr}) & {(1 << bits) - 1:#x}u)"


# --- moves -------------------------------------------------------------------------------------------------------

@handles("mov")
def mov(e, insn):
    dst, src = insn.operands
    e.line(e.write(insn, dst, e.read(insn, src, bits_of(dst))))


@handles("movzx")
def movzx(e, insn):
    dst, src = insn.operands
    e.line(e.write(insn, dst, e.read(insn, src)))


@handles("movsx")
def movsx(e, insn):
    dst, src = insn.operands
    cast = "int8_t" if src.size == 1 else "int16_t"
    e.line(e.write(insn, dst, f"uint32_t(int32_t({cast}({e.read(insn, src)})))"))


@handles("lea")
def lea(e, insn):
    dst, src = insn.operands
    e.line(e.write(insn, dst, e.address(insn, src)))


@handles("xchg")
def xchg(e, insn):
    a, b = insn.operands
    ma = e.mem_addr(insn, a)
    mb = e.mem_addr(insn, b)
    t = e.tmp()
    e.line(f"const uint32_t {t} = {e.read(insn, a, addr=ma)};")
    e.line(e.write(insn, a, e.read(insn, b, addr=mb), addr=ma))
    e.line(e.write(insn, b, t, addr=mb))


@handles("nop", "fnop", "prefetchnta", "prefetcht0", "prefetcht1", "prefetcht2", "sfence", "lfence", "mfence",
         "pause")
def nop(e, insn):
    pass


@handles("cdq")
def cdq(e, insn):
    e.line("edx = uint32_t(int32_t(eax) >> 31);")


@handles("cwde")
def cwde(e, insn):
    e.line("eax = uint32_t(int32_t(int16_t(eax)));")


@handles("cbw")
def cbw(e, insn):
    e.line("eax = (eax & 0xFFFF0000u) | uint16_t(int16_t(int8_t(eax)));")


@handles("cwd")
def cwd(e, insn):
    e.line("edx = (edx & 0xFFFF0000u) | ((eax & 0x8000u) ? 0xFFFFu : 0u);")


@handles("bswap")
def bswap(e, insn):
    r = REGS[insn.reg_name(insn.operands[0].reg)][0]
    e.line(f"{r} = ({r} >> 24) | (({r} >> 8) & 0xFF00u) | (({r} << 8) & 0xFF0000u) | ({r} << 24);")


# --- the stack ---------------------------------------------------------------------------------------------------

@handles("push")
def push(e, insn):
    op = insn.operands[0]
    t = e.tmp()
    value = e.read(insn, op, 32) if op.type != OP_IMM else hexu(op.imm)
    e.line(f"const uint32_t {t} = {value};")   # PUSH ESP pushes the value before the decrement
    size = op.size if op.size in (2, 4) else 4   # PUSH imm16 (66 6A, 66 68) pushes 2 bytes
    e.line(f"esp -= {size}u;")
    e.line(f"mem.store{32 if size == 4 else 16}(esp, uint{32 if size == 4 else 16}_t({t}));")


@handles("pop")
def pop(e, insn):
    op = insn.operands[0]
    t = e.tmp()
    e.line(f"const uint32_t {t} = mem.load32(esp);")
    e.line("esp += 4u;")
    # POP [ESP+n] computes the address after the increment, as the original does.
    e.line(e.write(insn, op, t))


@handles("pushal", "pushad")
def pushad(e, insn):
    e.line("{ const uint32_t old_esp = esp;")
    for r in ("eax", "ecx", "edx", "ebx", "old_esp", "ebp", "esi", "edi"):
        e.line(f"  esp -= 4u; mem.store32(esp, {r});")
    e.line("}")


@handles("popal", "popad")
def popad(e, insn):
    for r in ("edi", "esi", "ebp", None, "ebx", "edx", "ecx", "eax"):
        if r:
            e.line(f"{r} = mem.load32(esp);")
        e.line("esp += 4u;")


@handles("pushfd", "pushf")
def pushfd(e, insn):
    e.flags_used.update(sem.ALL)
    e.line("esp -= 4u;")
    e.line("mem.store32(esp, 0x2u | (cf ? 1u : 0u) | (pf ? 4u : 0u) | (zf ? 0x40u : 0u) | (sf ? 0x80u : 0u) | "
           "(c.direction ? 0x400u : 0u) | (of ? 0x800u : 0u) | 0x200u);")


@handles("popfd", "popf")
def popfd(e, insn):
    t = e.tmp()
    e.line(f"const uint32_t {t} = mem.load32(esp);")
    e.line("esp += 4u;")
    for flag, bit in ((sem.CF, 0x1), (sem.PF, 0x4), (sem.ZF, 0x40), (sem.SF, 0x80), (sem.OF, 0x800)):
        e.set_flag(insn, flag, f"({t} & {bit:#x}u) != 0")
    e.line(f"c.direction = ({t} >> 10) & 1u;")


@handles("les", "lds", "lfs", "lgs", "lss")
def load_far_pointer(e, insn):
    # LES r32, m16:32: the offset into the register; the selector is flat memory's, so it is dropped.
    dst, src = insn.operands
    e.line(e.write(insn, dst, f"mem.load32({e.address(insn, src)})"))


@handles("leave")
def leave(e, insn):
    e.line("esp = ebp;")
    e.line("ebp = mem.load32(esp);")
    e.line("esp += 4u;")


@handles("enter")
def enter(e, insn):
    size, level = insn.operands[0].imm, insn.operands[1].imm
    if level != 0:
        raise Untranslatable("ENTER with a nesting level")
    e.line("esp -= 4u; mem.store32(esp, ebp); ebp = esp;")
    e.line(f"esp -= {size}u;")


# --- arithmetic --------------------------------------------------------------------------------------------------

@handles("add", "sub", "adc", "sbb", "and", "or", "xor", "cmp", "test")
def binop(e, insn):
    m = insn.mnemonic
    dst, src = insn.operands
    bits = bits_of(dst)
    ma = e.mem_addr(insn, dst)
    a, b, r = e.tmp("a"), e.tmp("b"), e.tmp("r")
    e.line(f"const uint32_t {a} = {e.read(insn, dst, addr=ma)};")
    e.line(f"const uint32_t {b} = {e.read(insn, src, bits)};")
    live = e.live(insn)
    if m in ("add", "adc"):
        carry = ""
        if m == "adc":
            e.flags_used.add(sem.CF)
            carry = " + (cf ? 1ull : 0ull)"
        t = e.tmp("w")
        e.line(f"const uint64_t {t} = uint64_t({a}) + {b}{carry};")
        e.line(f"const uint32_t {r} = {mask(bits, f'uint32_t({t})')};")
        e.set_flag(insn, sem.CF, f"(({t} >> {bits}) & 1) != 0")
        e.set_flag(insn, sem.OF, f"(((({a} ^ {r}) & ({b} ^ {r})) >> {bits - 1}) & 1) != 0")
    elif m in ("sub", "sbb", "cmp"):
        if m == "sbb":
            e.flags_used.add(sem.CF)
            t = e.tmp("w")
            e.line(f"const uint64_t {t} = uint64_t({a}) - {b} - (cf ? 1ull : 0ull);")
            e.line(f"const uint32_t {r} = {mask(bits, f'uint32_t({t})')};")
            e.set_flag(insn, sem.CF, f"(({t} >> 63) & 1) != 0")   # the borrow out of the 64-bit difference
        else:
            e.line(f"const uint32_t {r} = {mask(bits, f'{a} - {b}')};")
            e.set_flag(insn, sem.CF, f"{a} < {b}")
        e.set_flag(insn, sem.OF, f"(((({a} ^ {b}) & ({a} ^ {r})) >> {bits - 1}) & 1) != 0")
    else:
        op = {"and": "&", "test": "&", "or": "|", "xor": "^"}[m]
        e.line(f"const uint32_t {r} = {a} {op} {b};")
        e.set_flag(insn, sem.CF, "false")
        e.set_flag(insn, sem.OF, "false")
    e.result_flags(insn, r, bits)
    if m not in ("cmp", "test"):
        e.line(e.write(insn, dst, r, addr=ma))


@handles("inc", "dec")
def incdec(e, insn):
    dst = insn.operands[0]
    bits = bits_of(dst)
    ma = e.mem_addr(insn, dst)
    a, r = e.tmp("a"), e.tmp("r")
    e.line(f"const uint32_t {a} = {e.read(insn, dst, addr=ma)};")
    sign = 1 << (bits - 1)
    if insn.mnemonic == "inc":
        e.line(f"const uint32_t {r} = {mask(bits, f'{a} + 1u')};")
        e.set_flag(insn, sem.OF, f"{r} == {sign:#x}u")
    else:
        e.line(f"const uint32_t {r} = {mask(bits, f'{a} - 1u')};")
        e.set_flag(insn, sem.OF, f"{a} == {sign:#x}u")
    e.result_flags(insn, r, bits)
    e.line(e.write(insn, dst, r, addr=ma))


@handles("neg")
def neg(e, insn):
    dst = insn.operands[0]
    bits = bits_of(dst)
    ma = e.mem_addr(insn, dst)
    a, r = e.tmp("a"), e.tmp("r")
    e.line(f"const uint32_t {a} = {e.read(insn, dst, addr=ma)};")
    e.line(f"const uint32_t {r} = {mask(bits, f'0u - {a}')};")
    e.set_flag(insn, sem.CF, f"{a} != 0")
    e.set_flag(insn, sem.OF, f"{a} == {1 << (bits - 1):#x}u")
    e.result_flags(insn, r, bits)
    e.line(e.write(insn, dst, r, addr=ma))


@handles("not")
def not_(e, insn):
    dst = insn.operands[0]
    ma = e.mem_addr(insn, dst)
    e.line(e.write(insn, dst, mask(bits_of(dst), f"~{e.read(insn, dst, addr=ma)}"), addr=ma))


@handles("mul")
def mul(e, insn):
    src = insn.operands[0]
    bits = bits_of(src)
    s = e.tmp("s")
    e.line(f"const uint32_t {s} = {e.read(insn, src)};")
    if bits == 32:
        p = e.tmp("p")
        e.line(f"const uint64_t {p} = uint64_t(eax) * {s};")
        e.line(f"eax = uint32_t({p}); edx = uint32_t({p} >> 32);")
        high = "edx != 0"
    elif bits == 16:
        e.line(f"const uint32_t p = (eax & 0xFFFFu) * {s};")
        e.line("eax = (eax & 0xFFFF0000u) | (p & 0xFFFFu); edx = (edx & 0xFFFF0000u) | (p >> 16);")
        high = "(p >> 16) != 0"
    else:
        e.line(f"const uint32_t p = (eax & 0xFFu) * {s};")
        e.line("eax = (eax & 0xFFFF0000u) | (p & 0xFFFFu);")
        high = "(p >> 8) != 0"
    e.set_flag(insn, sem.CF, high)
    e.set_flag(insn, sem.OF, high)
    for f in (sem.ZF, sem.SF, sem.PF):   # undefined after MUL: keep them defined for readers of junk
        e.set_flag(insn, f, "false")


@handles("imul")
def imul(e, insn):
    ops = insn.operands
    if len(ops) == 1:
        src = ops[0]
        bits = bits_of(src)
        if bits != 32:
            cast = "int8_t" if bits == 8 else "int16_t"
            p = e.tmp("p")
            e.line(f"const int32_t {p} = int32_t({cast}(eax)) * int32_t({cast}({e.read(insn, src)}));")
            if bits == 8:
                e.line(f"eax = (eax & 0xFFFF0000u) | uint16_t({p});")
            else:
                e.line(f"eax = (eax & 0xFFFF0000u) | uint16_t({p}); edx = (edx & 0xFFFF0000u) | uint16_t({p} >> 16);")
            ovf = f"{p} != int32_t({cast}({p}))"
        else:
            p = e.tmp("p")
            e.line(f"const int64_t {p} = int64_t(int32_t(eax)) * int64_t(int32_t({e.read(insn, src)}));")
            e.line(f"eax = uint32_t(uint64_t({p})); edx = uint32_t(uint64_t({p}) >> 32);")
            ovf = f"{p} != int64_t(int32_t(eax))"
    else:
        dst = ops[0]
        a = e.read(insn, ops[1] if len(ops) == 3 else dst)
        b = e.read(insn, ops[2] if len(ops) == 3 else ops[1], bits_of(dst))
        bits = bits_of(dst)
        cast = {16: "int16_t", 32: "int32_t"}[bits]
        p = e.tmp("p")
        e.line(f"const int64_t {p} = int64_t({cast}({a})) * int64_t({cast}({b}));")
        e.line(e.write(insn, dst, f"uint32_t(uint64_t({p}))"))
        ovf = f"{p} != int64_t({cast}({p}))"
    e.set_flag(insn, sem.CF, ovf)
    e.set_flag(insn, sem.OF, ovf)
    for f in (sem.ZF, sem.SF, sem.PF):
        e.set_flag(insn, f, "false")


@handles("div", "idiv")
def div(e, insn):
    src = insn.operands[0]
    bits = bits_of(src)
    v = e.read(insn, src)
    if bits == 32:
        fn = "div32" if insn.mnemonic == "div" else "idiv32"
        e.line(f"{fn}(eax, edx, {v}, {hexu(insn.address)});")
    elif insn.mnemonic == "div" and bits == 16:
        e.line(f"div16(eax, edx, uint16_t({v}), {hexu(insn.address)});")
    elif insn.mnemonic == "div" and bits == 8:
        e.line(f"div8(eax, uint8_t({v}), {hexu(insn.address)});")
    else:
        raise Untranslatable(f"{insn.mnemonic} of {bits} bits")
    for f in sem.ALL:
        e.set_flag(insn, f, "false")


# --- shifts and rotates ------------------------------------------------------------------------------------------

def count_of(e, insn, op_index):
    ops = insn.operands
    if len(ops) <= op_index:
        return "1u", 1
    c = ops[op_index]
    if c.type == OP_IMM:
        return f"{c.imm & 31}u", c.imm & 31
    return "(ecx & 31u)", None


@handles("shl", "sal", "shr", "sar")
def shift(e, insn):
    dst = insn.operands[0]
    bits = bits_of(dst)
    n, known = count_of(e, insn, 1)
    if known == 0:
        return
    ma = e.mem_addr(insn, dst)
    a, r, k = e.tmp("a"), e.tmp("r"), e.tmp("k")
    e.line(f"const uint32_t {a} = {e.read(insn, dst, addr=ma)};")
    e.line(f"const uint32_t {k} = {n};")
    m = insn.mnemonic
    if m in ("shl", "sal"):
        e.line(f"const uint32_t {r} = uint32_t((uint64_t({a}) << {k}) & {(1 << bits) - 1:#x}u);")
        cf = f"{k} <= {bits} && ((uint64_t({a}) >> ({bits} - {k})) & 1) != 0"
        of = f"(({r} >> {bits - 1}) & 1) != 0 ? !({cf}) : ({cf})"
    elif m == "shr":
        e.line(f"const uint32_t {r} = {k} >= {bits} ? 0u : {a} >> {k};")
        cf = f"(({a} >> ({k} - 1)) & 1) != 0"
        of = f"(({a} >> {bits - 1}) & 1) != 0"
    else:
        cast = {8: "int8_t", 16: "int16_t", 32: "int32_t"}[bits]
        e.line(f"const uint32_t {r} = {mask(bits, f'uint32_t(int32_t({cast}({a})) >> ({k} >= 32 ? 31 : {k}))')};")
        cf = f"((int32_t({cast}({a})) >> ({k} - 1 >= 31 ? 31 : {k} - 1)) & 1) != 0"
        of = "false"
    # A count of 0 leaves the operand and the flags alone (only possible when the count is in CL).
    guard = "" if known else f"if ({k} != 0) "
    live = e.live(insn)
    sets = []
    for flag, expr in ((sem.CF, cf), (sem.OF, of), (sem.ZF, f"{r} == 0"),
                       (sem.SF, f"(({r} >> {bits - 1}) & 1) != 0"), (sem.PF, f"parity({r})")):
        if flag in live:
            e.flags_used.add(flag)
            sets.append(f"{flag} = {expr};")
    e.line(guard + "{ " + " ".join(sets + [e.write(insn, dst, r, addr=ma)]) + " }")


@handles("rol", "ror")
def rotate(e, insn):
    dst = insn.operands[0]
    bits = bits_of(dst)
    n, known = count_of(e, insn, 1)
    ma = e.mem_addr(insn, dst)
    a, r, k = e.tmp("a"), e.tmp("r"), e.tmp("k")
    e.line(f"const uint32_t {a} = {e.read(insn, dst, addr=ma)};")
    e.line(f"const uint32_t {k} = {n} % {bits}u;")
    if insn.mnemonic == "rol":
        e.line(f"const uint32_t {r} = {mask(bits, f'{k} == 0 ? {a} : (({a} << {k}) | ({a} >> ({bits}u - {k})))')};")
        cf = f"({r} & 1) != 0"
        of = f"((({r} >> {bits - 1}) & 1) != 0) != ({r} & 1)"
    else:
        e.line(f"const uint32_t {r} = {mask(bits, f'{k} == 0 ? {a} : (({a} >> {k}) | ({a} << ({bits}u - {k})))')};")
        cf = f"(({r} >> {bits - 1}) & 1) != 0"
        of = f"((({r} >> {bits - 1}) ^ ({r} >> {bits - 2})) & 1) != 0"
    guard = "" if known else f"if (({n}) != 0) "
    sets = []
    for flag, expr in ((sem.CF, cf), (sem.OF, of)):
        if flag in e.live(insn):
            e.flags_used.add(flag)
            sets.append(f"{flag} = {expr};")
    e.line(guard + "{ " + " ".join(sets) + " }" if sets else "")
    e.line(e.write(insn, dst, r, addr=ma))


@handles("rcl", "rcr")
def rotate_carry(e, insn):
    dst = insn.operands[0]
    bits = bits_of(dst)
    n, known = count_of(e, insn, 1)
    ma = e.mem_addr(insn, dst)
    v, count, of_before = e.tmp("v"), e.tmp("n"), e.tmp("o")
    e.flags_used.add(sem.CF)
    e.line(f"uint32_t {v} = {e.read(insn, dst, addr=ma)};")
    e.line(f"const uint32_t {count} = ({n}) % {bits + 1}u;")
    of_live = sem.OF in e.live(insn)
    if of_live and insn.mnemonic == "rcr":
        # RCR's OF (defined for a 1-bit rotate): the destination's MSB before the rotate XOR CF.
        e.line(f"const bool {of_before} = ((({v} >> {bits - 1}) & 1) != 0) != cf;")
    e.line(f"for (uint32_t i = {count}; i != 0; --i) {{")
    if insn.mnemonic == "rcl":
        e.line(f"  const bool out = (({v} >> {bits - 1}) & 1) != 0;")
        e.line(f"  {v} = {mask(bits, f'({v} << 1) | (cf ? 1u : 0u)')}; cf = out;")
    else:
        e.line(f"  const bool out = ({v} & 1) != 0;")
        e.line(f"  {v} = ({v} >> 1) | (cf ? {1 << (bits - 1):#x}u : 0u); cf = out;")
    e.line("}")
    if of_live:
        # RCL's OF: the result's MSB XOR the new CF. A count of 0 leaves OF alone.
        e.flags_used.add(sem.OF)
        value = of_before if insn.mnemonic == "rcr" else f"((({v} >> {bits - 1}) & 1) != 0) != cf"
        e.line(f"if ({count} != 0) of = {value};")
    e.line(e.write(insn, dst, v, addr=ma))


@handles("shld", "shrd")
def double_shift(e, insn):
    dst, src = insn.operands[0], insn.operands[1]
    if bits_of(dst) != 32:
        raise Untranslatable(f"{insn.mnemonic} of {bits_of(dst)} bits")
    n, known = count_of(e, insn, 2)
    ma = e.mem_addr(insn, dst)
    if known is not None and known == 0:
        return   # a count of 0 changes nothing, flags included
    a, b, k, r = e.tmp("a"), e.tmp("b"), e.tmp("k"), e.tmp("r")
    e.line(f"const uint32_t {a} = {e.read(insn, dst, addr=ma)}; const uint32_t {b} = {e.read(insn, src)};")
    e.line(f"const uint32_t {k} = {n};")
    if insn.mnemonic == "shld":
        e.line(f"const uint32_t {r} = {k} == 0 ? {a} : ({a} << {k}) | ({b} >> (32u - {k}));")
        cf = f"(({a} >> (32u - {k})) & 1) != 0"
    else:
        e.line(f"const uint32_t {r} = {k} == 0 ? {a} : ({a} >> {k}) | ({b} << (32u - {k}));")
        cf = f"(({a} >> ({k} - 1)) & 1) != 0"
    sets = []
    for flag, expr in ((sem.CF, cf), (sem.ZF, f"{r} == 0"), (sem.SF, f"({r} >> 31) != 0"),
                       (sem.PF, f"parity({r})"), (sem.OF, f"(({r} ^ {a}) >> 31) != 0")):   # OF: a sign change
        if flag in e.live(insn):
            e.flags_used.add(flag)
            sets.append(f"{flag} = {expr};")
    e.line((f"if ({k} != 0) " if known is None else "") + "{ " + " ".join(sets) + " }")
    e.line(e.write(insn, dst, r, addr=ma))


# --- bits --------------------------------------------------------------------------------------------------------

@handles("bt", "bts", "btr", "btc")
def bit_test(e, insn):
    dst, src = insn.operands
    if dst.type == OP_MEM and src.type == OP_REG:
        # A bit string in memory: the register's signed offset can reach dwords around the address.
        off = e.tmp("o")
        e.line(f"const int32_t {off} = int32_t({e.read(insn, src)});")
        ma = e.tmp("ma")
        e.line(f"const uint32_t {ma} = {e.address(insn, dst)} + uint32_t(({off} >> 5) * 4);")
        bit = f"uint32_t({off} & 31)"
        value = f"mem.load32({ma})"
        size_store = lambda expr: f"mem.store32({ma}, {expr});"
    else:
        ma = e.mem_addr(insn, dst)
        bits = bits_of(dst)
        bit = f"({e.read(insn, src, 8)} % {bits}u)"
        value = e.read(insn, dst, addr=ma)
        size_store = lambda expr: e.write(insn, dst, expr, addr=ma)
    v, b = e.tmp("v"), e.tmp("i")
    e.line(f"const uint32_t {v} = {value}; const uint32_t {b} = {bit};")
    e.set_flag(insn, sem.CF, f"(({v} >> {b}) & 1) != 0")
    m = insn.mnemonic
    if m == "bts":
        e.line(size_store(f"{v} | (1u << {b})"))
    elif m == "btr":
        e.line(size_store(f"{v} & ~(1u << {b})"))
    elif m == "btc":
        e.line(size_store(f"{v} ^ (1u << {b})"))


@handles("bsf", "bsr")
def bit_scan(e, insn):
    dst, src = insn.operands
    v = e.tmp("v")
    e.line(f"const uint32_t {v} = {e.read(insn, src)};")
    e.set_flag(insn, sem.ZF, f"{v} == 0")
    loop = (f"uint32_t i = 0; while (((({v} >> i) & 1) == 0)) ++i;" if insn.mnemonic == "bsf" else
            f"uint32_t i = 31; while (((({v} >> i) & 1) == 0)) --i;")
    # A zero source leaves the destination alone (what the hardware does, and what MSVC's code never relies on).
    e.line(f"if ({v} != 0) {{ {loop} {e.write(insn, dst, 'i')} }}")


# --- conditions --------------------------------------------------------------------------------------------------

def setcc(e, insn):
    cc = sem.condition_of(insn.mnemonic, "set")
    e.line(e.write(insn, insn.operands[0], f"({e.cond(cc)}) ? 1u : 0u"))


def cmovcc(e, insn):
    cc = sem.condition_of(insn.mnemonic, "cmov")
    dst, src = insn.operands
    # CMOV always reads its source (a memory source faults even when the condition is false).
    v = e.tmp("v")
    e.line(f"const uint32_t {v} = {e.read(insn, src)};")
    e.line(f"if ({e.cond(cc)}) {e.write(insn, dst, v)}")


def jcc(e, insn):
    cc = sem.condition_of(insn.mnemonic, "j")
    target = fl.jump_target(insn)
    e.line(f"if ({e.cond(cc)}) {e.goto_or_tail(insn, target)}")


@handles("jecxz")
def jecxz(e, insn):
    e.line(f"if (ecx == 0) {e.goto_or_tail(insn, fl.jump_target(insn))}")


@handles("jcxz")
def jcxz(e, insn):
    e.line(f"if ((ecx & 0xFFFFu) == 0) {e.goto_or_tail(insn, fl.jump_target(insn))}")


@handles("loop")
def loop(e, insn):
    e.line(f"if (--ecx != 0) {e.goto_or_tail(insn, fl.jump_target(insn))}")


@handles("jmp")
def jmp(e, insn):
    target = fl.jump_target(insn)
    if target is not None:
        e.line(e.goto_or_tail(insn, target))
        return
    # jmp reg / jmp [mem] that is not a switch table: a tail call through a function pointer.
    t = e.tmp("jt")
    e.line(f"const uint32_t {t} = {e.read(insn, insn.operands[0])};")
    sync = ("c.eax = eax; c.ecx = ecx; c.edx = edx; c.ebx = ebx; c.esp = esp; c.ebp = ebp; c.esi = esi; "
            "c.edi = edi;")
    e.line(f"{sync} JSRF_RC_TAIL_INDIRECT({t}); return;")


@handles("clc")
def clc(e, insn):
    e.set_flag(insn, sem.CF, "false")


@handles("stc")
def stc(e, insn):
    e.set_flag(insn, sem.CF, "true")


@handles("cmc")
def cmc(e, insn):
    e.flags_used.add(sem.CF)
    e.set_flag(insn, sem.CF, "!cf")


@handles("cld")
def cld(e, insn):
    e.line("c.direction = 0;")


@handles("std")
def std(e, insn):
    e.line("c.direction = 1;")


@handles("sahf")
def sahf(e, insn):
    for flag, bit in ((sem.CF, 0x100), (sem.PF, 0x400), (sem.ZF, 0x4000), (sem.SF, 0x8000)):
        e.set_flag(insn, flag, f"(eax & {bit:#x}u) != 0")


@handles("lahf")
def lahf(e, insn):
    e.flags_used.update({sem.CF, sem.PF, sem.ZF, sem.SF})
    e.line("eax = (eax & 0xFFFF00FFu) | ((0x2u | (cf ? 1u : 0u) | (pf ? 4u : 0u) | (zf ? 0x40u : 0u) | "
           "(sf ? 0x80u : 0u)) << 8);")


# --- string instructions -----------------------------------------------------------------------------------------

STRING_SIZE = {"b": 1, "w": 2, "d": 4}


@handles("movsb", "movsw", "movsd", "rep movsb", "rep movsw", "rep movsd",
         "stosb", "stosw", "stosd", "rep stosb", "rep stosw", "rep stosd",
         "lodsb", "lodsw", "lodsd")
def string_move(e, insn):
    m = insn.mnemonic
    if m == "movsd" and insn.operands and insn.operands[0].type == OP_REG:
        raise Untranslatable("SSE2 movsd")
    base = m.split()[-1]
    size = STRING_SIZE[base[-1]]
    rep = m.startswith("rep")
    step = f"(c.direction ? uint32_t(-{size}) : {size}u)"
    if base.startswith("movs"):
        if rep:
            e.line(f"rep_movs<{size}>(esi, edi, ecx, c.direction);")
        else:
            e.line(f"mem.store{size * 8}(edi, mem.load{size * 8}(esi)); esi += {step}; edi += {step};")
    elif base.startswith("stos"):
        if rep:
            e.line(f"rep_stos<{size}>(eax, edi, ecx, c.direction);")
        else:
            e.line(f"mem.store{size * 8}(edi, uint{size * 8}_t(eax)); edi += {step};")
    else:
        write = {1: "eax = (eax & 0xFFFFFF00u) | mem.load8(esi);", 2: "eax = (eax & 0xFFFF0000u) | mem.load16(esi);",
                 4: "eax = mem.load32(esi);"}[size]
        if rep:
            raise Untranslatable("REP LODS")
        e.line(f"{write} esi += {step};")


@handles("scasb", "scasw", "scasd", "repne scasb", "repe scasb", "repne scasd", "repe scasd",
         "cmpsb", "cmpsw", "cmpsd", "repe cmpsb", "repne cmpsb", "repe cmpsd", "repne cmpsd")
def string_compare(e, insn):
    m = insn.mnemonic
    base = m.split()[-1]
    size = STRING_SIZE[base[-1]]
    bits = size * 8
    step = f"(c.direction ? uint32_t(-{size}) : {size}u)"
    scas = base.startswith("scas")
    a = f"uint32_t(uint{bits}_t(eax))" if scas else f"uint32_t(mem.load{bits}(esi))"
    b = f"uint32_t(mem.load{bits}(edi))"
    e.flags_used.update(sem.ALL)
    body = (f"const uint32_t a = {a}; const uint32_t b = {b}; const uint32_t r = {mask(bits, 'a - b')}; "
            f"cf = a < b; of = (((a ^ b) & (a ^ r)) >> {bits - 1} & 1) != 0; zf = r == 0; "
            f"sf = ((r >> {bits - 1}) & 1) != 0; pf = parity(r); "
            + ("" if scas else f"esi += {step}; ") + f"edi += {step};")
    if m.startswith("repe"):
        e.line(f"while (ecx != 0) {{ {body} --ecx; if (!zf) break; }}")
    elif m.startswith("repne"):
        e.line(f"while (ecx != 0) {{ {body} --ecx; if (zf) break; }}")
    else:
        e.line(f"{{ {body} }}")


# --- atomics (LOCK) ----------------------------------------------------------------------------------------------

def emit_locked(e, insn):
    """A LOCK read-modify-write of guest memory: the same translation inside the runtime's lock, which makes it
    atomic with respect to the other guest threads (spec M13-D3; in deterministic mode only one runs anyway)."""
    m = insn.mnemonic.replace("lock ", "")
    h = HANDLERS.get(m)
    if h is None:
        raise Untranslatable(f"no translation for 'lock {m}'")
    e.line("atomic_begin();")
    h(e, insn)
    e.line("atomic_end();")


@handles("xadd")
def xadd(e, insn):
    dst, src = insn.operands
    bits = bits_of(dst)
    ma = e.mem_addr(insn, dst)
    a, b, r = e.tmp("a"), e.tmp("b"), e.tmp("r")
    e.line(f"const uint32_t {a} = {e.read(insn, dst, addr=ma)}; const uint32_t {b} = {e.read(insn, src)};")
    e.line(f"const uint32_t {r} = {mask(bits, f'{a} + {b}')};")
    e.set_flag(insn, sem.CF, f"{r} < {a}")
    e.set_flag(insn, sem.OF, f"(((({a} ^ {r}) & ({b} ^ {r})) >> {bits - 1}) & 1) != 0")
    e.result_flags(insn, r, bits)
    e.line(e.write(insn, src, a))
    e.line(e.write(insn, dst, r, addr=ma))


@handles("cmpxchg")
def cmpxchg(e, insn):
    dst, src = insn.operands
    bits = bits_of(dst)
    ma = e.mem_addr(insn, dst)
    a, acc, r = e.tmp("a"), e.tmp("acc"), e.tmp("r")
    acc_read = e.reg_read({8: "al", 16: "ax", 32: "eax"}[bits])
    e.line(f"const uint32_t {a} = {e.read(insn, dst, addr=ma)}; const uint32_t {acc} = {acc_read};")
    e.line(f"const uint32_t {r} = {mask(bits, f'{acc} - {a}')};")
    e.flags_used.add(sem.ZF)
    e.line(f"zf = {acc} == {a};")
    e.set_flag(insn, sem.CF, f"{acc} < {a}")
    e.set_flag(insn, sem.OF, f"(((({acc} ^ {a}) & ({acc} ^ {r})) >> {bits - 1}) & 1) != 0")
    e.set_flag(insn, sem.SF, f"(({r} >> {bits - 1}) & 1) != 0")
    e.set_flag(insn, sem.PF, f"parity({r})")
    acc_write = e.reg_write({8: "al", 16: "ax", 32: "eax"}[bits], a)
    e.line(f"if (zf) {{ {e.write(insn, dst, e.read(insn, src), addr=ma)} }} else {{ {acc_write} }}")


# --- the rest ----------------------------------------------------------------------------------------------------

@handles("int3", "hlt", "ud2", "in", "out", "cli", "sti", "wbinvd", "iretd", "int", "invd", "rdmsr", "wrmsr",
         "lidt", "lgdt", "sidt", "sgdt", "cpuid")
def privileged(e, insn):
    e.line(f"stop({hexu(insn.address)}, \"{insn.mnemonic}: an instruction the translation does not carry out\");")


@handles("rdtsc")
def rdtsc(e, insn):
    e.line("{ const uint64_t ticks = read_timestamp(); eax = uint32_t(ticks); edx = uint32_t(ticks >> 32); }")


@handles("wait", "fwait")
def wait(e, insn):
    pass
