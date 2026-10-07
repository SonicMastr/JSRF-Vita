"""What each x86 instruction does to EFLAGS and to the x87 stack, for the translator's analyses (spec M13-D4, D5).

Flags are modelled as CF, PF, ZF, SF and OF. AF is read only by instructions this game does not use (DAA and the
like) and is left out; LAHF and PUSHFD write it as 0. DF is not a flag here: it is a field of the CPU context, set by
CLD/STD and read by the string instructions.
"""

CF, PF, ZF, SF, OF = "cf", "pf", "zf", "sf", "of"
ALL = frozenset((CF, PF, ZF, SF, OF))
NONE = frozenset()

# The flags each condition code reads, and its C++ test over the flag locals.
CONDITIONS = {
    "o": ({OF}, "of"), "no": ({OF}, "!of"),
    "b": ({CF}, "cf"), "c": ({CF}, "cf"), "nae": ({CF}, "cf"),
    "ae": ({CF}, "!cf"), "nb": ({CF}, "!cf"), "nc": ({CF}, "!cf"),
    "e": ({ZF}, "zf"), "z": ({ZF}, "zf"),
    "ne": ({ZF}, "!zf"), "nz": ({ZF}, "!zf"),
    "be": ({CF, ZF}, "(cf || zf)"), "na": ({CF, ZF}, "(cf || zf)"),
    "a": ({CF, ZF}, "(!cf && !zf)"), "nbe": ({CF, ZF}, "(!cf && !zf)"),
    "s": ({SF}, "sf"), "ns": ({SF}, "!sf"),
    "p": ({PF}, "pf"), "pe": ({PF}, "pf"),
    "np": ({PF}, "!pf"), "po": ({PF}, "!pf"),
    "l": ({SF, OF}, "(sf != of)"), "nge": ({SF, OF}, "(sf != of)"),
    "ge": ({SF, OF}, "(sf == of)"), "nl": ({SF, OF}, "(sf == of)"),
    "le": ({ZF, SF, OF}, "(zf || sf != of)"), "ng": ({ZF, SF, OF}, "(zf || sf != of)"),
    "g": ({ZF, SF, OF}, "(!zf && sf == of)"), "nle": ({ZF, SF, OF}, "(!zf && sf == of)"),
}


def condition_of(mnemonic, prefix):
    """The condition code of a jcc/setcc/cmovcc/fcmovcc mnemonic, or None."""
    if mnemonic.startswith(prefix):
        cc = mnemonic[len(prefix):]
        if cc in CONDITIONS:
            return cc
    return None


ARITH = {"add", "sub", "cmp", "neg", "xadd", "cmpxchg"}
CARRY_IN = {"adc", "sbb"}
LOGIC = {"and", "or", "xor", "test"}
SHIFTS = {"shl", "sal", "shr", "sar", "shld", "shrd"}
ROTATES = {"rol", "ror"}
CARRY_ROTATES = {"rcl", "rcr"}
STRING_COMPARE = {"scasb", "scasw", "scasd", "cmpsb", "cmpsw", "cmpsd"}


def flag_effects(insn, count_is_immediate_nonzero):
    """(reads, writes) of EFLAGS for `insn` (a capstone instruction). An instruction that leaves the flags unchanged
    in some case (a shift by a count that may be 0, a REP string compare with ECX 0) is a conditional writer: see
    conditional_writer(), which liveness uses so that such an instruction does not kill the flags it may keep."""
    m = insn.mnemonic.split()[-1]   # "rep movsd" -> "movsd"
    rep = insn.mnemonic.startswith("rep")
    if m in ARITH:
        return NONE, ALL
    if m in CARRY_IN:
        return frozenset({CF}), ALL
    if m in LOGIC:
        return NONE, ALL
    if m in ("inc", "dec"):
        return NONE, ALL - {CF}
    if m in SHIFTS:
        return NONE, ALL
    if m in ROTATES:
        return NONE, frozenset({CF, OF})
    if m in CARRY_ROTATES:
        return frozenset({CF, OF}), frozenset({CF, OF})
    if m in ("mul", "imul", "div", "idiv"):
        return NONE, ALL
    if m in ("bt", "bts", "btr", "btc"):
        return NONE, frozenset({CF})
    if m in ("bsf", "bsr"):
        return NONE, frozenset({ZF})
    if m in STRING_COMPARE:
        return NONE, ALL
    for prefix in ("j", "set", "cmov", "fcmov"):
        cc = condition_of(m, prefix)
        if cc:
            return frozenset(CONDITIONS[cc][0]), NONE
    if m in ("fcmovu", "fcmovnu"):
        return frozenset({PF}), NONE
    if m in ("fcmove", "fcmovne"):
        return frozenset({ZF}), NONE
    if m in ("fcmovb", "fcmovnb"):
        return frozenset({CF}), NONE
    if m in ("fcmovbe", "fcmovnbe"):
        return frozenset({CF, ZF}), NONE
    if m in ("loope", "loopz", "loopne", "loopnz"):
        return frozenset({ZF}), NONE
    if m == "sahf":
        return NONE, frozenset({SF, ZF, PF, CF})
    if m == "lahf":
        return frozenset({SF, ZF, PF, CF}), NONE
    if m in ("pushfd", "pushf"):
        return ALL, NONE
    if m in ("popfd", "popf"):
        return NONE, ALL
    if m in ("clc", "stc"):
        return NONE, frozenset({CF})
    if m == "cmc":
        return frozenset({CF}), frozenset({CF})
    if m in ("fcomi", "fcomip", "fcompi", "fucomi", "fucomip", "fucompi", "comiss", "ucomiss", "comisd", "ucomisd"):
        return NONE, ALL
    if m in ("call",):
        return NONE, ALL   # the callee leaves them undefined
    return NONE, NONE


def conditional_writer(insn, count_is_immediate_nonzero):
    """True for an instruction that may leave every flag it writes unchanged."""
    m = insn.mnemonic.split()[-1]
    if m in SHIFTS | ROTATES:
        return not count_is_immediate_nonzero
    return m in STRING_COMPARE and insn.mnemonic.startswith("rep")


# x87 stack effect: (values popped, values pushed), counting in the order the instruction does them.
X87_PUSH = {"fld", "fild", "fld1", "fldz", "fldpi", "fldl2e", "fldl2t", "fldlg2", "fldln2", "fbld"}
# capstone 5 spells FCOMIP/FUCOMIP (DF F0+i, DF E8+i) fcompi/fucompi; both spellings pop.
X87_POP1 = {"fstp", "fistp", "fisttp", "fcomp", "fucomp", "fcomip", "fucomip", "fcompi", "fucompi", "faddp", "fsubp",
            "fsubrp", "fmulp",
            "fdivp", "fdivrp", "fpatan", "fyl2x", "fyl2xp1", "fbstp", "ffreep"}
X87_POP2 = {"fcompp", "fucompp"}
X87_PUSH_AFTER = {"fsincos", "fptan"}   # replace ST0, then push one more


def x87_delta(insn):
    """The change of the x87 stack's depth, or None for an instruction that is not x87 or does not move it."""
    m = insn.mnemonic
    if m in X87_PUSH:
        return 1
    if m in X87_POP1:
        return -1
    if m in X87_POP2:
        return -2
    if m in X87_PUSH_AFTER:
        return 1
    return 0


def is_x87(insn):
    m = insn.mnemonic
    return m.startswith("f") or m == "wait"


def x87_reads(insn):
    """How deep into the stack `insn` reads before it changes it: the smallest depth it needs."""
    m = insn.mnemonic
    if m in X87_PUSH or m in ("fninit", "fnclex", "fnstsw", "fstsw", "fnstcw", "fstcw", "fldcw", "wait", "fwait",
                               "ffree", "fnop"):
        # FLD ST(i) reads ST(i) before pushing.
        if m == "fld" and insn.operands and insn.operands[0].type == 1:   # X86_OP_REG
            return st_index(insn, insn.operands[0].reg) + 1
        return 0
    need = 1
    for op in insn.operands:
        if op.type == 1:
            need = max(need, st_index(insn, op.reg) + 1)
    if m in X87_POP2 or m in ("fpatan", "fyl2x", "fyl2xp1", "fscale", "fprem", "fprem1") or \
            (m in ("faddp", "fsubp", "fsubrp", "fmulp", "fdivp", "fdivrp", "fcompp", "fucompp") and not insn.operands):
        need = max(need, 2)
    if m in ("fcom", "fcomp", "fucom", "fucomp") and not insn.operands:
        need = max(need, 2)
    return need


def st_index(insn, reg):
    """The i of an ST(i) register operand."""
    name = insn.reg_name(reg)
    if name in ("st(0)", "st0"):
        return 0
    return int(name.strip("st()"))
