"""The walk of a skeleton's meshes at its keys, one call a bone (jet2/port/game/bone_walk.h), beside the game's: writes
the game's DrawMeshTreeAtKeys and BlendAngles from KeyframeAnimation.cpp as the shadow tree has them without
bone_patches.py's edit, and builds and runs test_bone_walk.cpp on them and jet2/port/engine/MatrixStack.cpp. The texts
are Jet2's, so they are written into a temporary folder under $HOME/.cache, never inside the repository, and deleted."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PORT = TESTS.parents[1]
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='bone_walk')
shadow_text, function_text, JET2 = PATCHES['shadow_text'], PATCHES['function_text'], PATCHES['JET2']
EDITS = runpy.run_path(str(PORT / 'game' / 'bone_patches.py'))['GAME_EDITS']
ANIMATION = 'JSRF/Core/KeyframeAnimation.cpp'


def main():
    if not (JET2 / 'src' / 'JSRF').is_dir():
        print('test_bone_walk: skipped, no Jet2 clone')
        return 0
    text = shadow_text(ANIMATION)
    plain = text
    for name, old, new, count, why in EDITS:
        assert name == ANIMATION and plain.count(new) == count, why
        plain = plain.replace(new, old)
    assert plain != text and 'bone_walk.h' in text
    original = function_text(plain, 'void DrawMeshTreeAtKeys(')
    assert original.count('StoreMatrix(') == 1 and 'jet2' not in original, 'the walk is the game\'s'
    blend = function_text(plain, 'static void BlendAngles(')
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-game-bones-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'blend.inc').write_bytes(blend.encode('latin-1'))
        (out / 'original.inc').write_bytes(original.encode('latin-1'))
        flags = ['-std=c++17', '-O2', '-ffp-contract=off', '-DJET2_ENGINE_TEST', '-D__fastcall=',
                 '-I', str(TESTS / 'bone_stubs'), '-I', str(PORT / 'engine'), '-I', str(out)]
        subprocess.run(['g++', *flags, '-w', '-c', str(PORT / 'engine' / 'MatrixStack.cpp'), '-o', str(out / 'stack.o')],
                       check=True)
        subprocess.run(['g++', *flags, '-w', str(TESTS / 'test_bone_walk.cpp'), str(out / 'stack.o'), '-o',
                        str(out / 'bone_walk')], check=True)
        return subprocess.run([str(out / 'bone_walk')]).returncode


if __name__ == '__main__':
    sys.exit(main())
