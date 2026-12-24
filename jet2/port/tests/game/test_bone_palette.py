"""The loops over a skeleton's bones that jet2/port/game/bone_patches.py replaces: writes each one, before and after, from
the game's files as the shadow tree has them, and builds and runs test_bone_palette.cpp on them. The texts are Jet2's, so
they are written into a temporary folder under $HOME/.cache, never inside the repository, and deleted."""
import re
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PORT = TESTS.parents[1]
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='bone_palette')
shadow_text, JET2 = PATCHES['shadow_text'], PATCHES['JET2']
BONES = runpy.run_path(str(PORT / 'game' / 'bone_patches.py'))
rewrite, sites = BONES['one_call_a_skeleton'], BONES['PALETTE_SITES']
LOOPS = [BONES['PALETTE_LOOP'], BONES['CLOTH_LOOP']]

# A loop that sends the bones one by one, in any form.
ONE_BY_ONE = re.compile(r'SetShaderConstant\(\w+ \* 4 \+ 11,')


def files_of_the_game():
    """Every game file that has such a loop, by its name in the shadow tree; Jet2's overlay wins."""
    found = {}
    for root in (JET2 / 'Jet2Decomp' / 'src', JET2 / 'src'):
        for path in (root / 'JSRF').rglob('*.cpp'):
            found[path.relative_to(root).as_posix()] = bool(ONE_BY_ONE.search(path.read_text(encoding='latin-1')))
    return {rel for rel, has in found.items() if has}


def main():
    if not (JET2 / 'src' / 'JSRF').is_dir():
        print('test_bone_palette: skipped, no Jet2 clone')
        return 0
    assert files_of_the_game() == set(sites), sorted(files_of_the_game())
    functions = []
    for rel, expected in sorted(sites.items()):
        text = shadow_text(rel)
        rewritten, count = rewrite(text)
        assert count == expected, f'{rel}: {count} rewrites, expected {expected}'
        assert not ONE_BY_ONE.search(rewritten), f'{rel}: a loop is left'
        assert rewritten.index('bone_palette.h') < rewritten.index('jet2_bone_constants('), f'{rel}: the include'
        matches = [match[0] for loop in LOOPS for match in loop.finditer(text)]
        assert len(matches) == expected, rel
        for loop in matches:
            patched = rewrite('#include <stdint.h>\n' + loop)[0]
            patched = patched[patched.index('\n', patched.index('bone_palette.h')) + 1:]
            functions.append((rel, loop, patched))
    lines = []
    for index, (rel, loop, patched) in enumerate(functions):
        for name, body in (('original', loop), ('patched', patched)):
            lines.append(f'struct {name}{index} : Owner {{   // {rel}\n'
                         '    void run(Owner * other, Context * context, Context * vertex, ProgressMatrix * matrices) {\n'
                         f'{body}    }}\n}};\n')
    lines.append('#define FOR_EACH_LOOP(X) ' + ' '.join(f'X({index})' for index in range(len(functions))) + '\n')
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-game-palette-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'loops.inc').write_bytes(''.join(lines).encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O2', '-w', '-I', str(out), str(TESTS / 'test_bone_palette.cpp'), '-o',
                        str(out / 'bone_palette')], check=True)
        return subprocess.run([str(out / 'bone_palette')]).returncode


if __name__ == '__main__':
    sys.exit(main())
