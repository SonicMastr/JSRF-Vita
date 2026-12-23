#!/usr/bin/env python3
"""Says whether two device runs drew the same frames, from the frame digest's lines in their logs (spec M28-D17).

    python3 jet2/port/digest/compare_runs.py <log a> <log b> [--align-from TICK] [--align-draws N]

Both runs: `--env JET2_EVERY_TICK=1 --env JET2_DIGEST=<first tick>-<last tick> --env JET2_DIGEST_DETAIL=<draws>`.

Two runs of one build do not agree tick for tick. The game's state is a function of its ticks and of the tick at
which each step of a load ends, and a load ends when its files are read: on the device the boot's load ended at tick
45, 46 and 50 in three runs, and the title's load took 568, 583 and 548 ticks. So:

- Frames before `--align-from` (the loading screens) are compared under the shift of a few ticks that makes most of
  them equal, and must then be equal in the whole hash.
- The scene after the load is aligned on its first frame: the first at or after `--align-from` with at least
  `--align-draws` draws. Every aligned frame must agree in its count of draws, its shape hash and its vertex hash.
  The constants do not: a value that kept running during the load differs in every frame (the title has one, a single
  vertex constant register).
- The constants are read from the frame logged in detail, register by register: the tool prints which registers
  differ in how many draws. Compare that list with the one a control pair gives (two runs of the build before).
  Indices, shape, vertices and pixel constants of every detailed draw must agree.

Exit 0 when the runs drew the same frames by those rules, 1 when not, 2 when they cannot be compared."""
import argparse
import collections
import re
import sys

FRAME = re.compile(r'digest tick (\d+) frame (\d+) draws (\d+) hash (\w+) shape (\w+) constants (\w+) vertices (\w+)')
DETAIL = re.compile(r'digest detail frame (\d+) draw (\d+) (.*)')
BEFORE_SHIFTS = range(-8, 9)   # ticks; the boot's load ended up to 5 ticks apart in the runs measured


def read_run(lines):
    """The digest lines of a log: {'frames': {tick: (draws, hash, shape, constants, vertices)}, 'detail': [draw]}, a
    detailed draw being its named fields (indices, shape, vertices, pixel, vertex)."""
    frames, detail = {}, []
    for line in lines:
        match = FRAME.search(line)
        if match:
            frames[int(match.group(1))] = (int(match.group(3)),) + match.group(4, 5, 6, 7)
            continue
        match = DETAIL.search(line)
        if match:
            words = match.group(3).split()
            detail.append(dict(zip(words[0::2], words[1::2])))
    return {'frames': frames, 'detail': detail}


def scene_start(frames, align_from, align_draws):
    """The tick of the first frame at or after `align_from` with at least `align_draws` draws."""
    ticks = [tick for tick, frame in frames.items() if tick >= align_from and frame[0] >= align_draws]
    if not ticks:
        raise ValueError(f'no frame with {align_draws} draws at or after tick {align_from}')
    return min(ticks)


def differing_registers(a, b):
    """The registers (two digits each in a detail line) in which two blocks of constants differ."""
    return tuple(i // 2 for i in range(0, max(len(a), len(b)), 2) if a[i:i + 2] != b[i:i + 2])


def compare(a, b, align_from, align_draws):
    """The report of the module's rules for two runs read by read_run."""
    def before(shift):
        return [(a['frames'][tick], b['frames'][tick + shift]) for tick in sorted(a['frames'])
                if tick < align_from and tick + shift < align_from and tick + shift in b['frames']]

    def equal_hashes(pairs):
        return sum(x[1] == y[1] for x, y in pairs)

    shift = max(BEFORE_SHIFTS, key=lambda candidate: (equal_hashes(before(candidate)), -abs(candidate)))
    loading = before(shift)

    start_a = scene_start(a['frames'], align_from, align_draws)
    start_b = scene_start(b['frames'], align_from, align_draws)
    scene = [(a['frames'][tick], b['frames'][tick - start_a + start_b]) for tick in sorted(a['frames'])
             if tick >= start_a and tick - start_a + start_b in b['frames']]
    parts = {'draws': 0, 'shape': 2, 'vertices': 4, 'constants': 3}
    aligned = {'frames': len(scene)}
    aligned.update({name: sum(x[at] == y[at] for x, y in scene) for name, at in parts.items()})

    differing = {key: 0 for key in ('indices', 'shape', 'vertices', 'pixel')}
    vertex_registers = collections.Counter()
    for x, y in zip(a['detail'], b['detail']):
        for key in differing:
            differing[key] += x.get(key) != y.get(key)
        if x.get('vertex') != y.get('vertex'):
            registers = differing_registers(x.get('vertex', ''), y.get('vertex', ''))
            vertex_registers[(max(len(x.get('vertex', '')), len(y.get('vertex', ''))) // 2, registers)] += 1

    same = (equal_hashes(loading) == len(loading)
            and len(scene) > 0
            and all(aligned[name] == len(scene) for name in ('draws', 'shape', 'vertices'))
            and len(a['detail']) == len(b['detail'])
            and not any(differing.values()))
    return {'before_shift': shift, 'before': {'frames': len(loading), 'hash': equal_hashes(loading)},
            'starts': (start_a, start_b), 'aligned': aligned,
            'detail_draws': (len(a['detail']), len(b['detail'])), 'detail_differing': differing,
            'vertex_registers': dict(vertex_registers), 'same_frames': same}


def print_report(report):
    before, aligned = report['before'], report['aligned']
    print(f"before the load (second run {report['before_shift']:+d} ticks): {before['frames']} frames, "
          f"equal hashes {before['hash']}")
    print(f"the scene starts at tick {report['starts'][0]} and {report['starts'][1]}; aligned {aligned['frames']} "
          f"frames: equal draws {aligned['draws']}, shape {aligned['shape']}, vertices {aligned['vertices']}, "
          f"constants {aligned['constants']}")
    print(f"detailed frame: {report['detail_draws'][0]} and {report['detail_draws'][1]} draws; differing in "
          + ', '.join(f'{key} {count}' for key, count in report['detail_differing'].items()))
    for (length, registers), draws in sorted(report['vertex_registers'].items()):
        print(f'  vertex constants: {draws} draws differ in registers {list(registers)} of {length}')
    print('same frames' if report['same_frames'] else 'DIFFERENT frames')


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('log_a')
    parser.add_argument('log_b')
    parser.add_argument('--align-from', type=int, default=2438,
                        help="the tick the scene's load begins at (default: the title's, 2438)")
    parser.add_argument('--align-draws', type=int, default=200,
                        help='draws of the first frame of the scene to align on (default 200)')
    arguments = parser.parse_args()
    runs = []
    for path in (arguments.log_a, arguments.log_b):
        with open(path, encoding='utf-8', errors='replace') as log:
            runs.append(read_run(log))
    try:
        report = compare(runs[0], runs[1], arguments.align_from, arguments.align_draws)
    except ValueError as error:
        print(f'cannot compare: {error}')
        return 2
    print_report(report)
    return 0 if report['same_frames'] else 1


if __name__ == '__main__':
    sys.exit(main())
