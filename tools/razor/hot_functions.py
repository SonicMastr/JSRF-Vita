#!/usr/bin/env python3
"""hot_functions.py <elf> <out.txt> <cpu.db> <image base> [<cpu.db> <image base>...]: the functions Razor CPU captures
found busy, by the thread they run on, for the linker to put together (jet2/port/build/layout.py; the list is
jet2/port/build/hot_functions.txt).

    python3 tools/razor/hot_functions.py <street>/jet2.elf jet2/port/build/hot_functions.txt \\
        <street>/cpu.db 0x81034000 <market>/cpu.db 0x81044000

elf is the captured build's link/jet2.elf, one for all the captures, whose samples are added. The image base is where the
program lay during a capture (an address of the capture less the same one of the ELF, plus 0x81000000). A capture does
not say which thread a sample was of, so a function's file does (THREADS). Of each thread the functions with the most
samples a byte come first, up to KEPT of its samples; the few after those are not worth their place."""
import bisect
import re
import sqlite3
import subprocess
import sys
from collections import Counter
from contextlib import closing
from pathlib import Path

ELF_BASE = 0x81000000
KEPT = 0.985
TOOLS = '/usr/local/vitasdk/bin/arm-vita-eabi-'
# The first that fits the file's path; what fits none is the game's. In the order the linker puts them.
THREADS = [
    # the device thread decides the draws itself without the encode thread (gxm/decider.h), so theirs lie side by side
    ('encode', r'port/gxm/(alpha|region|decider)'),
    ('device', r'host_patched/(device|textures|shaders)\.cpp|port/device/|port/calls/(replay|device_)|'
               r'port/gxm/(encode|gpu_gxm|constant|objects|resources|scans|geometry|records)'),
    ('render', r'port/gxm/'),
    ('mixer', r'sound|spatial|/audio/'),
    ('game', r''),
]


def symbols(listing):
    """[(address, size, name)] of nm -S -n's functions, by address."""
    found = []
    for line in listing.splitlines():
        parts = line.split()
        if len(parts) == 4 and parts[2] in 'tTwW':
            found.append((int(parts[0], 16), int(parts[1], 16), parts[3]))
    return sorted(found)


def samples(functions, hits, slide):
    """{index of the function: its samples}; an address in none is left out."""
    starts = [address for address, _, _ in functions]
    counts = Counter()
    for address, count in hits:
        index = bisect.bisect_right(starts, address - slide) - 1
        if index >= 0 and address - slide < functions[index][0] + max(functions[index][1], 2):
            counts[index] += count
    return counts


def thread_of(source):
    return next(name for name, pattern in THREADS if re.search(pattern, source))


def plain(name):
    """Without the number ThinLTO gives a static function it made visible."""
    return re.sub(r'\.llvm\.\d+$', '', name)


def hottest(counted, kept=KEPT):
    """The names of [(samples, size, name)] with the most samples a byte, that hold `kept` of the samples."""
    total, taken, chosen = sum(count for count, _, _ in counted), 0, []
    for entry in sorted(counted, key=lambda e: (-e[0], e[2])):
        if taken >= kept * total:
            break
        taken += entry[0]
        chosen.append(entry)
    chosen.sort(key=lambda e: (-e[0] / max(e[1], 1), e[2]))
    return list(dict.fromkeys(plain(name) for _, _, name in chosen))


def text_of(threads):
    head = ('# The functions that are busy, by thread, for layout.py. Written by tools/razor/hot_functions.py from a CPU\n'
            '# capture on the Vita; made again when the hot paths have changed a good deal.\n')
    return head + ''.join(f'\n[{name}]\n' + ''.join(f'{f}\n' for f in functions) for name, functions in threads)


def captures_of(arguments):
    """[(database, how far the program lay from its ELF's addresses)] of <cpu.db> <image base> pairs."""
    return [(database, int(base, 16) - ELF_BASE) for database, base in zip(arguments[::2], arguments[1::2])]


def main(arguments):
    if len(arguments) < 4 or len(arguments) % 2:
        raise SystemExit(__doc__)
    elf, out = arguments[:2]
    functions = symbols(subprocess.run([TOOLS + 'nm', '-S', '-n', elf], capture_output=True, text=True, check=True).stdout)
    counts = Counter()
    for database, slide in captures_of(arguments[2:]):
        with closing(sqlite3.connect(f'file:{Path(database).resolve()}?mode=ro&immutable=1', uri=True)) as db:
            counts += samples(functions, db.execute('select Address, HitCount from HitCount'), slide)
    indexes = sorted(counts)
    sources = subprocess.run([TOOLS + 'addr2line', '-e', elf], input='\n'.join(hex(functions[i][0]) for i in indexes),
                             capture_output=True, text=True, check=True).stdout.splitlines()
    by_thread = {name: [] for name, _ in THREADS}
    for index, source in zip(indexes, sources):
        by_thread[thread_of(source)].append((counts[index], functions[index][1], functions[index][2]))
    threads = [(name, hottest(entries)) for name, entries in by_thread.items()]
    Path(out).write_text(text_of(threads), encoding='utf-8', newline='\n')
    sizes = {plain(name): size for _, size, name in functions}
    for name, chosen in threads:
        print(f'{name}: {len(chosen)} functions, {sum(sizes[f] for f in chosen) / 1024:.0f} KB')


if __name__ == '__main__':
    main(sys.argv[1:])
