"""Writes CSysColiManager::TransformModel and PointsBounds, without and with jet2/port/game's edits of them, into a
temporary folder under $HOME/.cache (the texts are Jet2's, never written inside the repository), and builds and runs
test_pose_model.cpp with them and engine/GameLoops.cpp over the neon_shim."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='pose_model')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
GAME_EDITS = PATCHES['PATCHES']['GAME_EDITS']
CARS_PATCHES = runpy.run_path(str(TESTS.parents[1] / 'game' / 'cars_patches.py'), run_name='pose_model')
COLLISION = 'JSRF/Stage/CSysColiManager.cpp'
FUNCTIONS = ['void CSysColiManager::PointsBounds(AABB * outBounds',
             'void CSysColiManager::TransformModel(ObjectCollisionModel * model)']


def main():
    text = shadow_text(COLLISION)
    plain = text
    # the posing's edits, then the one of PointsBounds (game_patches.py), taken out again
    points = [edit for edit in GAME_EDITS if edit[0] == COLLISION and 'jet2_points_bounds' in edit[2]]
    assert len(points) == 1
    for name, old, new, count, why in list(reversed(CARS_PATCHES['POSE_EDITS'])) + points:
        assert plain.count(new) == count, why
        plain = plain.replace(new, old)
    original = [function_text(plain, signature) for signature in FUNCTIONS]
    patched = [function_text(text, signature) for signature in FUNCTIONS]
    assert 'TransformVertex(' in original[1] and 'jet2_pose_vertices(' in patched[1]
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-game-pose-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        (out / 'original.inc').write_bytes('\n\n'.join(original).encode('latin-1'))
        (out / 'patched.inc').write_bytes('\n\n'.join(patched).encode('latin-1'))
        engine = TESTS.parents[1] / 'engine'
        flags = ['g++', '-std=c++17', '-O2', '-U__x86_64__', '-I', str(TESTS / 'neon_shim')]
        subprocess.run(flags + ['-Wall', '-Wextra', '-Werror', '-c', str(engine / 'GameLoops.cpp'), '-o',
                                str(out / 'loops.o')], check=True)
        subprocess.run(['g++', '-std=c++17', '-O2', '-w', '-I', str(out), str(TESTS / 'test_pose_model.cpp'),
                        str(out / 'loops.o'), '-o', str(out / 'pose_model')], check=True)
        return subprocess.run([str(out / 'pose_model')]).returncode


if __name__ == '__main__':
    sys.exit(main())
