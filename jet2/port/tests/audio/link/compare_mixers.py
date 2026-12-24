"""Holds the samples of two runs of test_mixer_compare.cpp together (32-bit floats): the difference must be below
-90 dB of the signal, in all and at its worst sample against full scale.

    python3 compare_mixers.py <samples before> <samples after>
"""
import math
import sys
from array import array

LIMIT = -90.0


def decibels(ratio):
    return 20 * math.log10(ratio) if ratio > 0 else -math.inf


def main():
    before, after = array('f'), array('f')
    for values, path in ((before, sys.argv[1]), (after, sys.argv[2])):
        with open(path, 'rb') as file:
            values.frombytes(file.read())
    if len(before) != len(after) or not before:
        sys.exit(f'{len(before)} samples and {len(after)}')
    signal = math.sqrt(sum(v * v for v in before) / len(before))
    difference = [a - b for a, b in zip(after, before)]
    rms = math.sqrt(sum(v * v for v in difference) / len(difference))
    worst = max(map(abs, difference))
    if not signal:
        sys.exit('no signal')
    print(f'{len(before)} samples, signal {decibels(signal):.1f} dB, difference {decibels(rms / signal):.1f} dB of it, '
          f'worst sample {decibels(worst):.1f} dB of full scale')
    if decibels(rms / signal) > LIMIT or decibels(worst) > LIMIT:
        sys.exit(f'the difference is over {LIMIT} dB')


if __name__ == '__main__':
    main()
