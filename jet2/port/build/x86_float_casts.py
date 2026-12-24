#!/usr/bin/env python3
"""x86_float_casts.py <in.ll> <out.ll>: makes float-to-integer conversions in LLVM IR give what the Xbox's code gave.

The game was compiled for x86, where a float or double becomes an integer through CVTTSS2SI or the CRT's _ftol
(0x0017C4E4 in the XBE): a 32-bit or 64-bit signed truncation whose low bits the code then keeps. So a negative
value converted to an unsigned type wraps (-1.0f -> 0xFFFFFFFF, and 0xFFFF as a WORD), and so does a value too large
for a short (40000.0f -> -25536). The game relies on it: for its 16-bit angles, and where it subtracts a negative step
from an unsigned counter to raise it (the versus game's pause menu fades in that way).

The game's units are compiled with -fno-strict-float-cast-overflow, so that no conversion is undefined and none is
folded away. Clang then writes calls of llvm.fptoui.sat and llvm.fptosi.sat, which clamp to the result's range: a
negative value becomes 0 unsigned. This pass rewrites them in optimized IR, just before code generation:

  fptoui.sat to i32               ->  x >= 2^31 ? fptoui.sat(x) : fptosi.sat(x)   (two VCVTs and a select)
  fptoui.sat, fptosi.sat to i8, i16   ->  trunc(fptosi.sat(x) to i32)            (the low bits)

Signed conversions to 32 and 64 bits already agree with x86 for every value in range and are left. What still differs:
a value outside the signed 32-bit range gives 0x80000000 on x86 and the nearest limit here; a NaN gives 0x80000000 on
x86 and 0 here; and a value the compiler already knows is folded, clamped, before this pass sees the conversion (none of
the game's is, 2026-12-24). Any other conversion stops the build (UnknownConversion): a compiler or a flag that writes them in another way must not pass
unseen, as the plain fptoui this file once looked for did.
"""
import re
import sys

CALL = re.compile(r'^(?P<indent>\s*)(?P<result>%[\w.$-]+|%"[^"]+") = (?:tail |notail )?call (?:noundef )?'
                  r'i(?P<bits>8|16|32|64) @llvm\.fpto(?P<sign>[us])i\.sat\.i(?P=bits)\.(?P<type>f32|f64)'
                  r'\((?P<argument>(?:float|double) [^()]+)\)(?P<rest>.*)$')
ANY_CONVERSION = re.compile(r' = (?:.*\bcall\b.*@llvm\.fpto[us]i\.sat\.|fpto[us]i\b)')
# 2147483648.0 as LLVM prints a float or a double constant
TWO_TO_31 = '0x41E0000000000000'


class UnknownConversion(Exception):
    """A float-to-integer conversion in a form this pass does not know."""


def rewrite(lines):
    """The IR's lines with the conversions rewritten, and how many there were."""
    out = []
    count = 0
    signed_types = set()   # f32, f64: the types whose signed conversion the new lines call
    for line in lines:
        match = CALL.match(line.rstrip('\n'))
        if not match:
            if ANY_CONVERSION.search(line):
                raise UnknownConversion(line.strip())
            out.append(line)
            continue
        bits, unsigned = match['bits'], match['sign'] == 'u'
        if not unsigned and bits in ('32', '64'):
            out.append(line)
            continue
        if bits == '64':
            raise UnknownConversion(line.strip())
        count += 1
        signed_types.add(match['type'])
        indent, result, kind, argument, rest = match.group('indent', 'result', 'type', 'argument', 'rest')
        stem = result[1:].strip('"')
        low, high, above = (f'%"{stem}.x86{suffix}"' for suffix in ('s', 'u', 'c'))
        out.append(f'{indent}{low} = call i32 @llvm.fptosi.sat.i32.{kind}({argument}){rest}\n')
        if bits == '32':
            debug = re.search(r', !dbg !\d+', rest)
            debug = debug.group() if debug else ''
            out.append(f'{indent}{high} = call i32 @llvm.fptoui.sat.i32.{kind}({argument}){rest}\n')
            out.append(f'{indent}{above} = fcmp oge {argument.replace("noundef ", "")}, {TWO_TO_31}{debug}\n')
            out.append(f'{indent}{result} = select i1 {above}, i32 {high}, i32 {low}{debug}\n')
        else:
            out.append(f'{indent}{result} = trunc i32 {low} to i{bits}\n')
    for kind in sorted(signed_types):
        name = f'@llvm.fptosi.sat.i32.{kind}'
        if not any(line.startswith('declare') and name + '(' in line for line in lines):
            out.append(f'declare i32 {name}({"float" if kind == "f32" else "double"})\n')
    return out, count


def main():
    with open(sys.argv[1], encoding='utf-8', errors='surrogateescape') as source:
        lines = source.readlines()
    try:
        out, _ = rewrite(lines)
    except UnknownConversion as unknown:
        sys.exit(f'x86_float_casts.py: {sys.argv[1]}: error: a float-to-integer conversion this pass does not know: '
                 f'{unknown}')
    with open(sys.argv[2], 'w', encoding='utf-8', errors='surrogateescape', newline='\n') as target:
        target.writelines(out)


if __name__ == '__main__':
    main()
