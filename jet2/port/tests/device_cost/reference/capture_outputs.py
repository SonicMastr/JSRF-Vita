"""Writes a copy of the user's Jet2 clone's host/shaders.cpp, outside the repository, whose RunVertexProgram also
keeps the output registers other than the position (jet2_outputs), so that compare_rows.cpp sees every value a
program writes.

    python3 capture_outputs.py <Jet2 clone> <file to write>

Jet2 has no licence: nothing of it is kept in this repository, so the file may not be written inside it."""
import sys
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[5]

# The one statement that writes an output register: only the position, address 0, is kept there.
ANCHOR = '''		if (outMask && toOutput && (outAddress & 15) == 0 && ((outFromIlu && ilu) || (!outFromIlu && mac && mac < 13)))
			write(r[12], outFromIlu ? L : M, outMask);
'''
CAPTURED = '''		if (outMask && toOutput && ((outFromIlu && ilu) || (!outFromIlu && mac && mac < 13)))
			write((outAddress & 15) == 0 ? r[12] : jet2_outputs[outAddress & 15], outFromIlu ? L : M, outMask);
'''


def patched(source):
    start = 'void RunVertexProgram('
    if source.count(ANCHOR) != 1 or source.count(start) != 1:
        raise SystemExit('capture_outputs: shaders.cpp has changed: an anchor is not there once')
    return source.replace(start, 'float jet2_outputs[16][4];\n' + start).replace(ANCHOR, CAPTURED)


def main():
    clone, out = Path(sys.argv[1]), Path(sys.argv[2]).resolve()
    if REPOSITORY in out.parents:
        raise SystemExit(f'capture_outputs: {out} is inside the repository')
    source = (clone / 'host' / 'shaders.cpp').read_text(encoding='utf-8')
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(patched(source), encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
