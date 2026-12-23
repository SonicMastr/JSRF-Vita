"""Takes host/shaders.cpp's RunVertexProgram out of the user's Jet2 clone into a file of its own, outside the
repository, so that compare_with_jet2.cpp can run it beside jet2/port/device/position_program.cpp.

    python3 extract_run_vertex_program.py <Jet2 clone> <file to write>

Jet2 has no licence: nothing of it is kept in this repository, so the file may not be written inside it."""
import re
import sys
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[5]

# What the function needs of Jet2's headers: the two integer names.
PRELUDE = '''// Written by jet2/port/tests/device_cost/reference/extract_run_vertex_program.py from the Jet2 clone.
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <algorithm>
typedef uint32_t DWORD;
typedef unsigned int UINT;
'''


def function_text(source, start):
    """The function that begins with `start`, to the closing brace in the first column."""
    at = source.index(start)
    return source[at:source.index('\n}\n', at) + 3]


def extract(source):
    field = re.search(r'^static uint32_t Field\(.*\}\n', source, re.M)
    if not field:
        raise SystemExit('extract_run_vertex_program: shaders.cpp has no one-line Field()')
    return PRELUDE + field.group(0) + function_text(source, 'void RunVertexProgram(')


def main():
    clone, out = Path(sys.argv[1]), Path(sys.argv[2]).resolve()
    if REPOSITORY in out.parents:
        raise SystemExit(f'extract_run_vertex_program: {out} is inside the repository')
    source = (clone / 'host' / 'shaders.cpp').read_text(encoding='utf-8')
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(extract(source), encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
