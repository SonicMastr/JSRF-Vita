"""M73: the places of jet2/port/game/pickup_repeat_patches.py in the game's CPlayer.cpp, and the walk of
pickup_repeat_game.h against the game's own Progress::Draw (test_pickup_walk.cpp). The game's texts are Jet2's, so they
are written into a temporary folder under $HOME/.cache, never inside the repository, and deleted."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
GAME = TESTS.parents[1] / 'game'
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='pickup_repeat')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']

PLAYER = 'JSRF/Player/CPlayer.cpp'
PROGRESS = 'JSRF/Mission/Progress.cpp'
FUNCTIONS = ['void Progress::Draw(Motion * anim, float frame) {', 'void Progress::DrawMeshes(ProgressMesh * mesh, int function) {',
             'void Progress::DrawMode0(Motion * anim, float frame) {', 'void Progress::DrawMode2(Motion * anim, float frame) {',
             'void Progress::DrawFlat(ProgressMesh * meshes, ProgressMesh * secondMesh_MAYBE) {']


def check_places():
    listed = function_text(shadow_text(PLAYER), 'void PickupList::DrawListDefault(unsigned phase) {')
    assert listed.count('jet2_pickup_draw(') == 6, listed.count('jet2_pickup_draw(')
    assert listed.count('->Draw(') == 1 and 'g_miscFile1Pointers[13]->Draw(' in listed   # phase 1 is the game's
    begin = 'SetAlphaTestEnable(FALSE);\n\t\t\tjet2_pickup_begin();'
    assert listed.count(begin) == 1 and listed.index(begin) < listed.index('for (i = 0;')
    for model, motion in ((0, 0), (1, 0), (3, 2), (2, 1), (12, 5)):
        assert f'jet2_pickup_draw(g_miscFile1Pointers[{model}], g_miscFile4Pointers[{motion}], ' in listed
    print('pickup places: OK')


def main():
    check_places()
    unit = shadow_text(PROGRESS)
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-pickup-walk-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'progress.inc').write_bytes('\n\n'.join(function_text(unit, f) for f in FUNCTIONS).encode('latin-1'))
        # -Wno-maybe-uninitialized: GCC's false warning on a call through a member function pointer with the sanitizers
        subprocess.run(['g++', '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                        '-Wno-unused-parameter', '-Wno-maybe-uninitialized', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all',
                        '-I', str(out), '-I', str(GAME), str(TESTS / 'test_pickup_walk.cpp'), '-o', str(out / 'walk')],
                       check=True)
        return subprocess.run([str(out / 'walk')]).returncode


if __name__ == '__main__':
    sys.exit(main())
