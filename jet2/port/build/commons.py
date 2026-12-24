"""Writes CRI's common variables as an assembly file for the link (spec M28).

CRI's C units declare some variables `extern` that no unit defines: in 2002 they were commons, which the linker
gave room behind .bss. The decompilation lists them in CRI/data_00269A40.asm as `COMM NEAR _name:BYTE:size`. This
writes the same list as `.comm name, size, 8` (zero-filled, as commons are), without the x86 C names' underscore.

Usage: python commons.py <data_00269A40.asm> <out.S>
"""
import re
import sys


def main():
    listing, out = sys.argv[1:3]
    commons = re.findall(r'^COMM NEAR _(\w+):BYTE:(\d+)', open(listing, encoding='latin-1').read(), re.M)
    if not commons:
        raise SystemExit(f'commons: no COMM lines in {listing}')
    with open(out, 'w', newline='\n') as file:
        file.write('@ Written by jet2/port/build/commons.py: the commons of the CRI library, zero-filled.\n')
        for name, size in commons:
            file.write(f'    .comm {name}, {size}, 8\n')
    print(f'commons: {len(commons)} written')


if __name__ == '__main__':
    main()
