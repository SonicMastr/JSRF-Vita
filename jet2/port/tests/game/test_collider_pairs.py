"""Writes CSysColiManager::TestQueryPairs, without and with jet2/port/game/cars_patches.py's PAIR_EDITS, into a
temporary folder under $HOME/.cache (the text is Jet2's, never written inside the repository), and builds and runs
test_collider_pairs.cpp with it. Also checks that each of the six tests of a pair begins with the masks, as the table
relies on."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='collider_pairs')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
CARS_PATCHES = runpy.run_path(str(TESTS.parents[1] / 'game' / 'cars_patches.py'), run_name='collider_pairs')
COLLISION = 'JSRF/Stage/CSysColiManager.cpp'
TESTS_OF_A_PAIR = ['SphereVsSphere', 'SphereVsCapsule', 'SphereVsBox', 'CylinderVsCylinder', 'CylinderVsBox', 'BoxVsBox']
MASKS_FIRST = 'if ((((a->mask1 & b->mask2) | (a->mask2 & b->mask1)) != 0)\n\t\t&& BoundsOverlap('


def main():
    text = shadow_text(COLLISION)
    for name in TESTS_OF_A_PAIR:
        body = function_text(text, f'void CSysColiManager::{name}(')
        statements = [line for line in body.splitlines()[1:] if line.strip() and not line.strip().startswith('//')]
        assert statements[0].strip() == 'float distance;' or statements[0].strip().startswith('if (((('), name
        assert MASKS_FIRST in body, name
    plain = text
    for name, old, new, count, why in reversed(CARS_PATCHES['PAIR_EDITS']):
        assert plain.count(new) == count, why
        plain = plain.replace(new, old)
    signature = 'void CSysColiManager::TestQueryPairs()'
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-game-pairs-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'original.inc').write_bytes(function_text(plain, signature).encode('latin-1'))
        (out / 'patched.inc').write_bytes(function_text(text, signature).encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-I', str(out),
                        str(TESTS / 'test_collider_pairs.cpp'), '-o', str(out / 'pairs')], check=True)
        return subprocess.run([str(out / 'pairs')]).returncode


if __name__ == '__main__':
    sys.exit(main())
