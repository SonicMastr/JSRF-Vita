#!/usr/bin/env python3
"""check_thumb.py <jet2.elf>: with the game's and the host's code in Thumb and the libraries', ARM veneers and hand
written code in ARM, every direct branch must enter its target in the target's mode, and every function symbol (which
is what a pointer to it holds) must carry the Thumb bit exactly when its code is Thumb. The linker script's PROVIDE()s
(link.py's folded functions) are symbols too."""
import bisect
import re
import subprocess
import sys

import config

BRANCH = re.compile(r'^\s*([0-9a-f]+):\s+(?:[0-9a-f]{4}(?: [0-9a-f]{4})?|[0-9a-f]{8})\s+(bl|blx|b)(?:\.[nw])?\s+([0-9a-f]+) <')


def output(command):
    return subprocess.run(command, capture_output=True, text=True, errors='replace', check=True).stdout


def modes(nm, elf):
    """(addresses, 't'/'a'/'d') of the mapping symbols, in order."""
    found = []
    for line in output([nm, '--special-syms', '-n', elf]).splitlines():
        parts = line.split()
        if len(parts) == 3 and re.fullmatch(r'\$[tad](\..*)?', parts[2]):
            found.append((int(parts[0], 16), parts[2][1]))
    found.sort()
    return [a for a, _ in found], [m for _, m in found]


def main():
    elf = sys.argv[1]
    sdk = config.environment_path('VITASDK', '/usr/local/vitasdk')
    tool = lambda name: str(sdk / 'bin' / f'arm-vita-eabi-{name}')
    addresses, kinds = modes(tool('nm'), elf)

    def mode(address):
        at = bisect.bisect_right(addresses, address) - 1
        return kinds[at] if at >= 0 else '?'

    branches = wrong_branches = 0
    listing = subprocess.Popen([tool('objdump'), '-d', elf], stdout=subprocess.PIPE, text=True, errors='replace')
    for line in listing.stdout:
        match = BRANCH.match(line)
        if not match:
            continue
        source, name, target = int(match.group(1), 16), match.group(2), int(match.group(3), 16)
        source_mode, target_mode = mode(source), mode(target)
        if source_mode == 'd':
            continue
        branches += 1
        if (name == 'blx') != (source_mode != target_mode):
            wrong_branches += 1
            print(f'branch {line.strip()}: from {source_mode} to {target_mode}')

    symbols = wrong_symbols = 0
    for line in output([tool('readelf'), '-s', '-W', elf]).splitlines():
        parts = line.split()
        if len(parts) < 8 or parts[3] != 'FUNC' or parts[6] == 'UND':
            continue
        value = int(parts[1], 16)
        if not value:
            continue
        symbols += 1
        if bool(value & 1) != (mode(value & ~1) == 't'):
            wrong_symbols += 1
            print(f'symbol {parts[7]}: value {value:#x}, code {mode(value & ~1)}')

    print(f'check_thumb: {branches} direct branches, {wrong_branches} in the wrong mode; {symbols} function symbols, '
          f'{wrong_symbols} with the wrong Thumb bit')
    raise SystemExit(1 if wrong_branches or wrong_symbols else 0)


if __name__ == '__main__':
    main()
