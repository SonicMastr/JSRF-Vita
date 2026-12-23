#!/usr/bin/env python3
"""sample_profile.py <cpu.db> <elf> <image base> <out.prof>: a Razor CPU capture as a sample profile for clang.

clang's -fprofile-sample-use takes a file that says, for each function, how many samples fell on each of its lines
(LLVM's text format, llvm/docs and SampleProfReader.cpp). With it the compiler lays the measured paths out first,
inlines by measured heat, and marks hot and cold functions, which the linker then groups (.text.hot, .text.unlikely).
Razor's capture holds a count for each sampled address; llvm-symbolizer answers, from the ELF's debug information, the
chain of inlined frames at an address and the line each function starts at. This file joins the two.

What a count means here: Razor samples the program counter, so an address's count is the time spent on it, not how
often it ran. That is what AutoFDO takes too when a processor records no branches.

  line offset      a frame's line minus the first line of its function, modulo 65536 (FunctionSamples::getLineOffset)
  discriminator    the base one, taken out of DWARF's value as LLVM packs it (DILocation::encodeComponent)
  a line's count   the largest count among its addresses: every instruction of a line that ran n times took its own
                   share of the time, and the sum would count the line once for each instruction
  total            every sample of the function, inlined frames included
  head             the largest count in the function's first 16 bytes, an estimate of how often it was entered: the
                   loader makes it the entry count, and every block's count is scaled from that

The profile is made from the game's code as the user's own build compiled it: it is written only outside the
repository (AGENTS rule 3).
"""
import json
import shutil
import sqlite3
import struct
import subprocess
import sys
from collections import namedtuple
from contextlib import closing
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]
HEAD_BYTES = 16               # the first few instructions of a function: its registers pushed, its frame made
LLVM_BIN = Path('/usr/lib/llvm-18/bin')   # Ubuntu's, of the clang that compiles the port

# One frame at an address: the function's linkage name, the line, the function's first line, DWARF's discriminator.
Frame = namedtuple('Frame', 'name line start_line discriminator')


def find_tool(name):
    """The LLVM 18 tool `name`, or None: Ubuntu installs it as name-18 and under /usr/lib/llvm-18/bin."""
    found = shutil.which(name + '-18') or shutil.which(name)
    if found:
        return found
    beside = LLVM_BIN / name
    return str(beside) if beside.is_file() else None


def base_discriminator(raw):
    """LLVM packs three numbers into DWARF's discriminator; the first is the base. A zero is the single bit 1.
    Otherwise bit 0 is 0 and the number follows: five bits, a flag bit, and seven more bits when the flag is set
    (DILocation::getUnsignedFromPrefixEncoding)."""
    if raw & 1:
        return 0
    rest = raw >> 1
    low = rest & 0x1F
    return ((rest >> 1) & 0xFE0) | low if rest & 0x20 else low


def location(frame):
    return ((frame.line - frame.start_line) & 0xFFFF, base_discriminator(frame.discriminator))


class Context:
    """A function's samples, or those of one inlined copy of a function at a call line."""

    def __init__(self):
        self.total = 0
        self.lines = {}    # location: the largest count of an address there
        self.inlined = {}  # (location of the call, callee's name): Context


class Profile:
    def __init__(self):
        self.functions = {}   # linkage name: Context

    def add(self, frames, count):
        """`count` samples at an address whose frames, innermost first, are `frames`."""
        if not frames or frames[-1].name in ('', '??'):
            return
        context = self.functions.setdefault(frames[-1].name, Context())
        context.total += count
        for caller, callee in zip(reversed(frames), reversed(frames[:-1])):
            if caller.line == 0:      # the call has no line: the frames inside it cannot be placed
                return
            context = context.inlined.setdefault((location(caller), callee.name), Context())
            context.total += count
        leaf = frames[0]
        if leaf.line != 0:
            place = location(leaf)
            context.lines[place] = max(context.lines.get(place, 0), count)


def place_text(place):
    offset, discriminator = place
    return '%d.%d' % (offset, discriminator) if discriminator else '%d' % offset


def context_lines(context, depth, out):
    indent = ' ' * depth
    for place in sorted(context.lines):
        out.append('%s%s: %d\n' % (indent, place_text(place), context.lines[place]))
    for (place, callee) in sorted(context.inlined):
        inner = context.inlined[(place, callee)]
        out.append('%s%s: %s:%d\n' % (indent, place_text(place), callee, inner.total))
        context_lines(inner, depth + 1, out)


def text_of(profile, heads):
    """LLVM's text format: `name:total:head`, then a line for each place, one space deeper for each inlined frame."""
    out = []
    for name in sorted(profile.functions, key=lambda n: (-profile.functions[n].total, n)):
        context = profile.functions[name]
        out.append('%s:%d:%d\n' % (name, context.total, heads.get(name, 0)))
        context_lines(context, 1, out)
    return ''.join(out)


def note_head(heads, name, start, address, count):
    if start is not None and start <= address < start + HEAD_BYTES:
        heads[name] = max(heads.get(name, 0), count)


def frames_of_answer(line):
    """One line of llvm-symbolizer's JSON: (address, frames innermost first, the outer function's first address)."""
    answer = json.loads(line)
    frames = [Frame(s.get('FunctionName', ''), int(s.get('Line', 0)), int(s.get('StartLine', 0)),
                    int(s.get('Discriminator', 0))) for s in answer.get('Symbol', [])]
    start = answer['Symbol'][-1].get('StartAddress') if frames else None
    return int(answer['Address'], 16), frames, int(start, 16) if start else None


def symbolize(symbolizer, elf, addresses):
    """{address: (frames, the outer function's first address)} for every address llvm-symbolizer knows."""
    asked = ''.join('0x%x\n' % a for a in addresses)
    answered = subprocess.run([symbolizer, '--obj=' + str(elf), '--inlines', '--no-demangle', '--output-style=JSON'],
                              input=asked, capture_output=True, text=True, check=True).stdout
    found = {}
    for line in answered.splitlines():
        if line.startswith('{'):
            address, frames, start = frames_of_answer(line)
            found[address] = (frames, start)
    return found


def code_range(elf):
    """(first address, bytes) of the 32-bit little-endian ELF's segment that is loaded and may be executed."""
    data = Path(elf).read_bytes()[:0x10000]
    if data[:6] != b'\x7fELF\x01\x01':
        raise SystemExit('sample_profile: %s is not a 32-bit little-endian ELF' % elf)
    table, = struct.unpack_from('<I', data, 0x1C)                 # e_phoff
    entry_bytes, entries = struct.unpack_from('<HH', data, 0x2A)   # e_phentsize, e_phnum
    for index in range(entries):
        kind, _, address, _, _, in_memory, flags = struct.unpack_from('<7I', data, table + index * entry_bytes)
        if kind == 1 and flags & 1:                                # PT_LOAD, PF_X
            return address, in_memory
    raise SystemExit('sample_profile: %s has no segment of code' % elf)


def hits_of(db_path, image_base, linked_at, size):
    """{address as linked: samples} of the capture's addresses inside the program's `size` bytes. Razor gives a Thumb
    address with its low bit set or clear, as a number or as text."""
    moved = image_base - linked_at
    hits = {}
    with closing(sqlite3.connect(str(db_path))) as db:
        rows = db.execute('SELECT Address,HitCount FROM HitCount').fetchall()
    for address, count in rows:
        address = ((int(address, 0) if isinstance(address, str) else int(address)) & ~1) - moved
        if linked_at <= address < linked_at + size:
            hits[address] = hits.get(address, 0) + int(count)
    return hits


def build(hits, answers):
    profile, heads = Profile(), {}
    for address in sorted(hits):
        frames, start = answers.get(address, ([], None))
        profile.add(frames, hits[address])
        if frames:
            note_head(heads, frames[-1].name, start, address, hits[address])
    return profile, heads


def check_output(path):
    if REPOSITORY in Path(path).resolve().parents:
        raise SystemExit('sample_profile: %s is inside the repository; the profile is made from the game' % path)


def main(db_path, elf, image_base, out_path):
    check_output(out_path)
    symbolizer = find_tool('llvm-symbolizer')
    if symbolizer is None:
        raise SystemExit('sample_profile: no llvm-symbolizer (Ubuntu: the llvm-18 package)')
    linked_at, size = code_range(elf)
    hits = hits_of(db_path, int(image_base, 16), linked_at, size)
    answers = symbolize(symbolizer, elf, sorted(hits))
    profile, heads = build(hits, answers)
    Path(out_path).write_text(text_of(profile, heads))
    samples = sum(hits.values())
    placed = sum(context.total for context in profile.functions.values())
    print('sample_profile: %d addresses, %d samples, %d in %d functions (%.1f%%), %d with head samples' % (
        len(hits), samples, placed, len(profile.functions), 100.0 * placed / max(samples, 1), len(heads)))


if __name__ == '__main__':
    if len(sys.argv) != 5:
        raise SystemExit(__doc__.splitlines()[0])
    main(*sys.argv[1:])
