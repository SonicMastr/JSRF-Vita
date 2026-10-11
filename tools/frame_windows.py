"""Compare identical complete frame windows from host-monotonic log stamps (M16-D1)."""
import argparse
import json
from pathlib import Path
import re


FRAME = re.compile(r'\[(\d+)\]\[\d+\] INFO: frame (\d+): [\d.]+ fps')


def read_windows(path):
    raw = Path(path).read_bytes()
    encoding = 'utf-16' if raw.startswith((b'\xff\xfe', b'\xfe\xff')) else 'utf-8-sig'
    result = {}
    previous = None
    seen = set()
    for line in raw.decode(encoding, errors='replace').splitlines():
        match = FRAME.search(line)
        if not match:
            continue
        stamp, frame = int(match[1]), int(match[2])
        if frame in seen:
            raise ValueError(f'{path}: repeated frame {frame}; use one run per log')
        seen.add(frame)
        if previous and frame - previous[1] == 30:
            elapsed = stamp - previous[0]
            if elapsed <= 0:
                raise ValueError(f'{path}: nonpositive frame window at {frame}')
            result[frame] = elapsed
        previous = stamp, frame
    if not result:
        raise ValueError(f'{path}: no complete 30-frame windows')
    return result


def compare(before, after, phases):
    report = []
    for name, lo, hi in phases:
        frames = sorted(frame for frame in before.keys() & after.keys() if lo <= frame <= hi)
        if not frames:
            raise ValueError(f'no matching phase windows for {name} [{lo}, {hi}]')
        base = sum(before[frame] for frame in frames)
        candidate = sum(after[frame] for frame in frames)
        if min(base, candidate) <= 0:
            raise ValueError('nonpositive phase duration')
        report.append({'phase': name, 'window_ends': frames, 'frames': 30 * len(frames),
                       'baseline_ms': base, 'candidate_ms': candidate,
                       'baseline_fps': 30000 * len(frames) / base,
                       'candidate_fps': 30000 * len(frames) / candidate,
                       'fps_change_percent': 100 * (base / candidate - 1),
                       'window_details': [{'end': f, 'before_ms': before[f], 'after_ms': after[f]}
                                          for f in frames]})
    return report


def phase_argument(value):
    try:
        name, lo, hi = value.split(':')
        lo, hi = int(lo), int(hi)
        if not name or lo < 30 or lo > hi:
            raise ValueError()
        return name, lo, hi
    except ValueError:
        raise argparse.ArgumentTypeError('phase must be name:first-window-end:last-window-end')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline')
    parser.add_argument('candidate')
    parser.add_argument('--phase', action='append', type=phase_argument,
                        help='Repeat for explicit windows in a shorter exploratory run.')
    parser.add_argument('--output', type=Path, help='Write a new JSON report after validating every phase.')
    args = parser.parse_args()
    try:
        report = compare(read_windows(args.baseline), read_windows(args.candidate),
                         args.phase or [('title', 2251, 2341), ('garage', 2851, 3571)])
        encoded = json.dumps(report, indent=2) + '\n'
        if args.output:
            # Exclusive creation preserves earlier evidence and avoids empty reports on validation failure.
            with args.output.open('x', encoding='utf-8', newline='\n') as output:
                output.write(encoded)
        else:
            print(encoded, end='')
    except (OSError, ValueError) as error:
        parser.exit(1, f'frame windows: {error}\n')


if __name__ == '__main__':
    main()
