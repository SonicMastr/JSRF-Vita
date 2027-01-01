"""The collision walks' NEON filter (game/collision_far.h, M40), checked against the game's own text: CSysColiManager's
RunQueries, CollectObjectTriangles, QueryObjects and the list functions, without and with the edits of
game/collision_patches.py, give the same result arrays byte for byte on random stages, objects and queries, with the
filter and with it checked, and the same records with the kept boxes of game/triangle_boxes.h (test_collision_far.cpp),
with AddressSanitizer and UBSan.

The texts are Jet2's, so they are written into a temporary folder under $HOME/.cache, never inside the repository, and
deleted."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PORT = TESTS.parents[1]
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='collision_far')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
FAR = runpy.run_path(str(PORT / 'game' / 'collision_patches.py'))
EDITS = FAR['GAME_EDITS']
MANAGER = FAR['MANAGER']
HEADER = 'JSRF/Stage/CSysColiManager.hpp'

FUNCTIONS = ['void CSysColiManager::reset() {',
             'void CSysColiManager::registerStageCollisions(',
             'void CSysColiManager::registerStageGrindPath(',
             'void CSysColiManager::registerObjectCollisions(',
             'void CSysColiManager::addQuery(',
             'BOOL CSysColiManager::AxisBoxesOverlap(',
             'void CSysColiManager::TriangleBounds(',
             'void CSysColiManager::RunQueries() {',
             'void CSysColiManager::CollectObjectTriangles(',
             'void CSysColiManager::QueryObjects() {',
             'void CSysColiManager::calledDuringExec() {']
# the game's data types the functions use, in the header's order
TYPES = ['AABB', 'CollisionTriangle', 'CollisionModel', 'CollisionModelGroup', 'Collisions', 'CollisionsEntry',
         'GrindPathNode', 'GrindPath', 'GrindPathGroup', 'GrindPathEntry', 'ObjectCollisionEntry', 'LineSegment',
         'StageCollisionQueryResult', 'ObjectCollisionTriangle', 'CollisionQueryResults', 'CollisionQuery',
         'ObjectModelTriangle', 'ObjectCollisionModel', 'ObjectModelNode', 'ObjectCollisionPoint',
         'ObjectCollisionNode', 'ObjectGrindPathNodeHit', 'ObjectGrindPathNode', 'ObjectGrindPathEntry']


def without_edits(rel, text):
    for name, old, new, count, why in reversed(EDITS):
        if name == rel:
            found = text.count(new)
            assert found == count, f'{rel}: {found} of the {count} places of: {why}'
            text = text.replace(new, old)
    return text


def types_text(header):
    out = []
    start = header.index('template <unsigned MOST> struct ColiCount {')
    out.append(header[start:header.index('\n};', start) + 3])
    for name in TYPES:
        start = header.index(f'struct {name} {{')
        out.append(header[start:header.index('\n};', start) + 3])
    return '\n\n'.join(out) + '\n'


def cache():
    folder = Path.home() / '.cache'
    folder.mkdir(exist_ok=True)
    return folder


def main():
    patched = shadow_text(MANAGER)
    for name, old, new, count, why in EDITS:
        assert name != MANAGER or patched.count(new) == count, f'{name}: {patched.count(new)} of {count}: {why}'
    with tempfile.TemporaryDirectory(prefix='jet2-collision-far-', dir=cache()) as folder:   # deleted at the end
        out = Path(folder)
        original = without_edits(MANAGER, patched)
        texts = {'original': original, 'patched': patched}
        # the same walks with a filter that would throw out every triangle: the check must count every recorded one,
        # and the results stay the game's
        planted = patched
        for call in ('jet2_far::stage_outside(', 'jet2_far::object_outside('):
            assert planted.count(call) == 1, call
            planted = planted.replace(call, 'planted_outside(')
        texts['planted'] = planted
        for label, text in texts.items():
            functions = [function_text(text, signature) for signature in FUNCTIONS]
            (out / f'{label}_collision.inc').write_bytes('\n\n'.join(functions).encode('latin-1'))
        (out / 'collision_types.inc').write_bytes(types_text(shadow_text(HEADER)).encode('latin-1'))
        program = str(out / 'collision_far')
        subprocess.run(['g++', '-std=c++17', '-O2', '-g', '-ffp-contract=off', '-fpermissive', '-w',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(TESTS / 'test_collision_far.cpp'),
                        '-I', str(TESTS / 'neon_shim'), '-I', str(out), '-I', str(TESTS), '-I', str(PORT / 'game'),
                        '-o', program], check=True)
        return subprocess.run([program]).returncode


if __name__ == '__main__':
    sys.exit(main())
