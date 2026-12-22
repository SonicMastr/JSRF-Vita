#!/usr/bin/env python3
"""x86_float_casts.py <in.ll> <out.ll>: makes float-to-integer conversions in LLVM IR give what the Xbox's code gave.

The game was compiled for x86, where a float or double becomes an integer through CVTTSS2SI or the CRT's _ftol
(0x0017C4E4 in the XBE): a 32-bit or 64-bit signed truncation whose low bits the code then keeps. So a negative
value converted to an unsigned type wraps (-1.0f -> 0xFFFFFFFF, and 0xFFFF as a WORD), which the game relies on for
its 16-bit angles. ARM's VCVT saturates instead: a negative value becomes 0 unsigned. This pass rewrites the scalar
conversions of optimized IR, just before code generation:

  fptoui to i32          ->  x >= 2^31 ? fptoui(x) : fptosi(x)     (two VCVTs and a select; _ftol's low dword)
  fptoui to i8 or i16    ->  trunc(fptosi(x) to i32)               (the wrap of a negative angle)

Signed conversions already agree with x86 for every value in range. What still differs, and is left: a value outside
the signed 32-bit range gives 0x80000000 on x86 and saturates here, and a NaN gives 0x80000000 on x86 and 0 here.
"""
import re
import sys

CONVERSION = re.compile(r'^(\s*)(%[\w.$-]+|%"[^"]+") = fptoui (float|double) (.+) to i(8|16|32)(.*)$')
# 2147483648.0 as LLVM prints a float or a double constant
TWO_TO_31 = '0x41E0000000000000'


def rewrite(lines):
    out = []
    count = 0
    for line in lines:
        match = CONVERSION.match(line.rstrip('\n'))
        if not match:
            out.append(line)
            continue
        indent, result, kind, operand, bits, rest = match.groups()
        stem = result[1:].strip('"')
        signed, unsigned, above = (f'%"{stem}.x86{suffix}"' for suffix in ('s', 'u', 'c'))
        count += 1
        if bits == '32':
            out.append(f'{indent}{signed} = fptosi {kind} {operand} to i32{rest}\n')
            out.append(f'{indent}{unsigned} = fptoui {kind} {operand} to i32{rest}\n')
            out.append(f'{indent}{above} = fcmp oge {kind} {operand}, {TWO_TO_31}\n')
            out.append(f'{indent}{result} = select i1 {above}, i32 {unsigned}, i32 {signed}\n')
        else:
            out.append(f'{indent}{signed} = fptosi {kind} {operand} to i32{rest}\n')
            out.append(f'{indent}{result} = trunc i32 {signed} to i{bits}\n')
    return out, count


def main():
    with open(sys.argv[1], encoding='utf-8', errors='surrogateescape') as source:
        out, _ = rewrite(source.readlines())
    with open(sys.argv[2], 'w', encoding='utf-8', errors='surrogateescape', newline='\n') as target:
        target.writelines(out)


if __name__ == '__main__':
    main()
