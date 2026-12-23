#!/usr/bin/env python3
"""check_waits.py <lto.elf> <plain.elf>: the waits that cross-unit inlining breaks.

A loop that polls a global through a function of another unit (`while (getVblankCount() == frame) {}`) works only while
the call is opaque. Once it is inlined, the load moves out of the loop, and the loop either never ends or (C++ may
assume loops end) disappears. Build both programs with JET2_GAME_FLAGS=-fno-finite-loops, one with JET2_LTO=0: nothing
disappears then, and a broken wait is a loop that changes no register and touches no memory. Every function with more of
those in the first program than in the second is printed."""
import collections
import re
import subprocess
import sys

import config

INSTRUCTION = re.compile(r'^\s*([0-9a-f]+):\t[0-9a-f ]+\t(\S+)(?:\t(.*))?$')
FUNCTION = re.compile(r'^[0-9a-f]+ <(.*)>:$')
BRANCH = re.compile(r'^b(eq|ne|cs|cc|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|al)?(\.[nw])?$')
CHANGES_NOTHING = re.compile(r'^(cmp|cmn|tst|teq|vcmpe?|vmrs|nop|it[te]*)(\.[a-z0-9.]+)?$')
VENEER = re.compile(r'_veneer$|_from_(thumb|arm)$')


def endless_loops(objdump, elf):
    """{function: how many of its loops can end only if another thread changes a register, which none can}."""
    found = collections.Counter()
    function, body = None, []
    listing = subprocess.Popen([objdump, '-d', '-C', elf], stdout=subprocess.PIPE, text=True, errors='replace')
    for line in listing.stdout:
        head = FUNCTION.match(line.rstrip('\n'))
        if head:
            function, body = head.group(1), []
            continue
        match = INSTRUCTION.match(line.rstrip('\n'))
        if not match or not function or VENEER.search(function):
            continue
        address, name, operands = int(match.group(1), 16), match.group(2), match.group(3) or ''
        body.append((address, name))
        target = re.match(r'([0-9a-f]+) <', operands)
        # a loop: a branch back into the same function (a branch back out of it is a tail call)
        if not BRANCH.match(name) or not target or not body[0][0] <= int(target.group(1), 16) <= address:
            continue
        inside = [n for a, n in body if a >= int(target.group(1), 16)]
        if inside and all(BRANCH.match(n) or CHANGES_NOTHING.match(n) for n in inside):
            found[function] += 1
    return found


def main():
    sdk = config.environment_path('VITASDK', '/usr/local/vitasdk')
    objdump = str(sdk / 'bin' / 'arm-vita-eabi-objdump')
    with_lto, without = endless_loops(objdump, sys.argv[1]), endless_loops(objdump, sys.argv[2])
    new = with_lto - without
    for function, count in sorted(new.items()):
        print(f'broken wait: {function} ({count})')
    print(f'check_waits: {sum(with_lto.values())} endless loops with ThinLTO, {sum(without.values())} without, '
          f'{sum(new.values())} new')
    raise SystemExit(1 if new else 0)


if __name__ == '__main__':
    main()
