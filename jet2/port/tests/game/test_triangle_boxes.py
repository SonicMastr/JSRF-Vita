"""The boxes kept for a stage's collision triangles (game/triangle_boxes.h, M78): test_triangle_boxes.cpp, with the
loader of a stage's file as the game has it and as game/collision_patches.py leaves it, under AddressSanitizer and
UBSan; and where Jet2's online doors, which change a stage's collision, let the boxes go.

The texts are Jet2's, so they are written into a temporary folder under $HOME/.cache, never inside the repository, and
deleted."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PORT = TESTS.parents[1]
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='triangle_boxes')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
EDITS = runpy.run_path(str(PORT / 'game' / 'collision_patches.py'))
LOADER, DOORS = EDITS['LOADER'], EDITS['DOORS']
BUILD = 'static BYTE * BuildCollisions(const BYTE * base) {'
RECORDS = ['AABB', 'CollisionTriangle', 'CollisionModel', 'CollisionModelGroup', 'Collisions']
OF_THE_FILE = ['CollisionsDisc', 'CollisionModelGroupDisc', 'CollisionModelDisc']


def struct_text(text, name):
    start = text.index(f'struct {name} {{')
    return text[start:text.index('\n};', start) + 3]


def without_edits(text):
    for name, old, new, count, why in reversed(EDITS['GAME_EDITS']):
        if name == LOADER:
            assert text.count(new) == count, why
            text = text.replace(new, old)
    return text


def check_doors():
    """The boxes of a stage are let go before anything of its collision is changed."""
    text = shadow_text(DOORS)
    stage = function_text(text, 'void NetDoorsStage(StageBin * stage, UINT missionId) {')
    forget = stage.index('jet2_boxes::forget(stage->GetCollisions());')
    assert stage.index('!Online()) return;') < forget < min(stage.index(call) for call in ('HallWalls(', 'CurtainsLow(',
                                                                                         'GuestLoad(', 'Alley('))
    guest = function_text(text, 'static void GuestLoad(StageBin * host) {')
    assert guest.index('StageBin(file)') < guest.index('jet2_boxes::forget(all);') < guest.index('.triangleCnt = 0;')


def main():
    check_doors()
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-triangle-boxes-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        patched = shadow_text(LOADER)
        for label, text in {'original': without_edits(patched), 'patched': patched}.items():
            (out / f'{label}_loader.inc').write_bytes(function_text(text, BUILD).encode('latin-1'))
        records, files = shadow_text('JSRF/Stage/CSysColiManager.hpp'), shadow_text('JSRF/Files/WideFiles.hpp')
        types = [struct_text(records, name) for name in RECORDS] + [struct_text(files, name) for name in OF_THE_FILE]
        (out / 'collision_types.inc').write_bytes('\n\n'.join(types).encode('latin-1'))
        program = str(out / 'triangle_boxes')
        subprocess.run(['g++', '-std=c++17', '-O2', '-g', '-ffp-contract=off', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        str(TESTS / 'test_triangle_boxes.cpp'), '-I', str(TESTS / 'neon_shim'), '-I', str(out),
                        '-I', str(PORT / 'game'), '-o', program], check=True)
        return subprocess.run([program]).returncode


if __name__ == '__main__':
    sys.exit(main())
