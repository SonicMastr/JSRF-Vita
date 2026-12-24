#!/usr/bin/env python3
"""ab_lines.py <jet2.log> [<from second> [<to second>]]: what a speed switch does, from one run that turned it on and off
(JET2_AB, jet2/port/profile/ab_switch.h).

Every line that comes once a second is taken apart into its numbers. For each number the mean with the switch on, the
mean with it off and the difference are printed, when the difference is over twice its own uncertainty (all of them with
--all). Lines within a second of a change are left out: they count both sides."""
import math
import re
import sys

NUMBER = re.compile(r'\d+(?:\.\d+)?')   # those in a name (D24S8) too: they do not differ
LINE = re.compile(r'\[\s*([\d.]+)\] (.*)')
SETTLE = 1.05   # seconds after a change


def read(lines, low, high):
    """{the line without its numbers: {True: [[numbers]], False: [[numbers]]}}"""
    found, state, since = {}, None, 0.0
    for line in lines:
        match = LINE.match(line)
        if not match:
            continue
        time, text = float(match.group(1)), match.group(2)
        if text in ('ab: on', 'ab: off'):
            state, since = text == 'ab: on', time
            continue
        if state is None or time < low or time > high or time - since < SETTLE:
            continue
        numbers = [float(n) for n in NUMBER.findall(text)]
        if numbers:
            sides = found.setdefault(NUMBER.sub('#', text), {True: [], False: []})
            sides[state].append(numbers)
    return found


def mean_and_error(values):
    mean = sum(values) / len(values)
    if len(values) < 2:
        return mean, math.inf
    return mean, math.sqrt(sum((v - mean) ** 2 for v in values) / (len(values) - 1) / len(values))


def compare(found, everything=False):
    """The report's lines."""
    report = []
    for shape, sides in found.items():
        if min(len(sides[True]), len(sides[False])) < 3:
            continue
        parts = shape.split('#')
        for index in range(len(parts) - 1):
            on, on_error = mean_and_error([numbers[index] for numbers in sides[True]])
            off, off_error = mean_and_error([numbers[index] for numbers in sides[False]])
            difference, error = on - off, math.hypot(on_error, off_error)
            if everything and (on or off) or difference and abs(difference) > 2 * error:
                name = (parts[index][-34:] + '#' + parts[index + 1][:16]).strip()
                report.append(f'{on:10.2f} on {off:10.2f} off {difference:+9.2f} +- {error:.2f}  '
                              f'[{len(sides[True])}/{len(sides[False])}]  {name}')
    return report


def main(arguments):
    everything = '--all' in arguments
    arguments = [a for a in arguments if a != '--all']
    if not arguments:
        raise SystemExit(__doc__)
    low = float(arguments[1]) if len(arguments) > 1 else 0.0
    high = float(arguments[2]) if len(arguments) > 2 else math.inf
    with open(arguments[0], encoding='utf-8', errors='replace') as log:
        report = compare(read(log, low, high), everything)
    print('\n'.join(report) or 'no difference over twice its uncertainty (or no "ab:" lines)')


if __name__ == '__main__':
    main(sys.argv[1:])
